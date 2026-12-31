// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "studio/links.h"

#include <sys/wait.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <memory>
#include <mutex>
#include <string_view>
#include <thread>
#include <utility>

#include "launch/links.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/instance/channel.h"
#include "nightcap/instance/instance_dir.h"
#include "nightcap/instance/launch_link.h"
#ifdef NIGHTCAP_HAS_DESKTOP_GIO
#include "nightcap/desktop/browser.h"
#include "nightcap/desktop/notification.h"
#endif

namespace nightcap::run {
namespace {

// Whether this Studio sent a sign-in to the browser. Only the Studio that asked can finish it: the other half of the
// login code never leaves its memory.
std::atomic<bool> g_asked_browser{false};

// Each sign-in this Studio sent to the browser, and where its answer arrives.
class SignIns {
public:
    void expect(const std::string& url) {
        const std::string key = nightcap::instance::studio_sign_in_key(url);
        const auto dir = nightcap::instance::InstanceDir::from_environment();
        if (key.empty() || !dir) return;
        nightcap::instance::ChannelOptions options;
        options.opens = nightcap::instance::is_studio_sign_in_link;
        options.sign_in_key = key;
        const std::lock_guard hold(mutex_);
        // The page opened a second time.
        std::erase_if(waiting_, [&](const Waiting& one) { return one.key == key; });
        auto started = nightcap::instance::Channel::start(*dir, std::move(options));
        if (!started) {
            std::fprintf(stderr, "[nightcap] sign-in: %s\n", started.error().message.c_str());
            return;
        }
        // Earlier tries stay open in browser tabs, and any of them may be the one finished.
        constexpr std::size_t kMostTries = 8;
        if (waiting_.size() == kMostTries) waiting_.erase(waiting_.begin());
        waiting_.push_back({key, std::move(*started)});
    }

    std::vector<std::string> take() {
        const std::lock_guard hold(mutex_);
        std::vector<std::string> links;
        for (const Waiting& one : waiting_) {
            for (std::string& link : one.channel->take_links()) links.push_back(std::move(link));
        }
        return links;
    }

private:
    struct Waiting {
        std::string key;
        std::shared_ptr<nightcap::instance::Channel> channel;
    };
    std::mutex mutex_;
    std::vector<Waiting> waiting_;
};

SignIns& sign_ins() {
    static SignIns all;
    return all;
}

// Studio's queue holds place files and sign-in links; each source takes its own kind and leaves the other.
std::vector<std::string> take_studio(bool (*wanted)(std::string_view)) {
    static std::vector<std::string> waiting;
    for (std::string& item : take_launch_links()) waiting.push_back(std::move(item));
    const auto taken = std::ranges::stable_partition(waiting, [&](const std::string& item) { return !wanted(item); });
    std::vector<std::string> items(std::make_move_iterator(taken.begin()), std::make_move_iterator(taken.end()));
    waiting.erase(taken.begin(), taken.end());
    return items;
}

std::string g_studio_executable;

void open_studio_copy(const nightcap::instance::StudioPlace& place) {
    nightcap::darwin::SpawnRequest request;
    request.program = g_studio_executable;
    request.arguments = {
        g_studio_executable,
        "-task",
        "EditPlace",
        "-placeId",
        std::to_string(place.place_id),
        "-universeId",
        std::to_string(place.universe_id)};
    pid_t pid = 0;
    if (const int error = nightcap::darwin::spawn_process(request, &pid); error != 0) {
        std::fprintf(stderr, "[nightcap] cannot open another Studio: %s\n", std::strerror(error));
        return;
    }
    std::thread([pid] {
        while (::waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {
        }
    }).detach();
}

}

void set_studio_executable(std::string executable) { g_studio_executable = std::move(executable); }

std::vector<std::string> take_studio_places() {
    for (const std::string& link : take_studio(nightcap::instance::is_studio_edit_link)) {
        if (const auto place = nightcap::instance::studio_edit_place(link)) open_studio_copy(*place);
    }
    return take_studio(nightcap::instance::is_roblox_place_path);
}

#ifdef NIGHTCAP_HAS_DESKTOP_GIO
bool open_for_studio(const std::string& url) {
    if (url.contains("roblox-studio-auth")) {
        g_asked_browser.store(true);
        sign_ins().expect(url);
    }
    return nightcap::desktop::OpenInDesktopBrowser(url);
}
#endif

void say_sign_in_ended() {
    std::fputs("[nightcap] the sign-in from the browser belongs to a Studio that was closed\n", stderr);
#ifdef NIGHTCAP_HAS_DESKTOP_GIO
    nightcap::desktop::ShowDesktopNotification(
        "Sign in to Studio again",
        "Studio was closed before the sign-in finished. Choose Login via Browser once more.");
#endif
}

std::vector<std::string> take_studio_sign_ins() {
    std::vector<std::string> links = take_studio(nightcap::instance::is_studio_sign_in_link);
    if (!links.empty() && !g_asked_browser.load()) say_sign_in_ended();
    for (std::string& answer : sign_ins().take()) links.push_back(std::move(answer));
    return links;
}

}
