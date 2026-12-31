// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "studio/instances.h"

#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include "launch/links.h"
#include "launch/relaunch.h"
#include "nightcap/darwin/appkit.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/instance/launch_link.h"

namespace nightcap::run {
namespace {

// The number of the lock a Studio hands to the copies it starts.
constexpr char kStudioLockVariable[] = "NIGHTCAP_STUDIO_LOCK";

}

std::filesystem::path studio_front_path(const nightcap::instance::InstanceDir& dir) {
    return dir.path() / "front.lock";
}

nightcap::instance::ChannelOptions studio_channel_options() {
    nightcap::instance::ChannelOptions options;
    options.on_quit = quit_app;
    options.opens = nightcap::instance::opens_in_studio;
    // A restart's new Studio waits for this one to close.
    options.on_raise = [](const std::string& token) {
        return !restarting() && nightcap::darwin::bring_app_to_front(std::chrono::seconds(1), token);
    };
    return options;
}

void share_studio_lock(const nightcap::instance::InstanceLock& lock) {
    nightcap::darwin::set_spawn_descriptor("RobloxStudio", kStudioLockVariable, lock.descriptor());
}

void keep_studio_lock(const nightcap::instance::InstanceDir& dir) {
    const char* const number = std::getenv(kStudioLockVariable);
    if (number == nullptr) return;
    auto lock = nightcap::instance::InstanceLock::adopt(dir.lock_path(), std::atoi(number));
    unsetenv(kStudioLockVariable);
    if (!lock) {
        std::fprintf(stderr, "[nightcap] Studio's lock: %s\n", lock.error().message.c_str());
        return;
    }
    static std::optional<nightcap::instance::InstanceLock> kept;
    kept.emplace(std::move(*lock));
    share_studio_lock(*kept);
}

bool runs_a_test(std::span<char* const> arguments) {
    for (std::size_t i = 0; i + 1 < arguments.size(); ++i) {
        if (std::string_view(arguments[i]) != "-task") continue;
        const std::string_view task = arguments[i + 1];
        return task.starts_with("Start") || task == "RunScript";
    }
    return false;
}

void answer_when_first_closes(const nightcap::instance::InstanceDir& dir) {
    std::thread([dir] {
        for (;;) {
            static std::optional<nightcap::instance::InstanceLock> front;
            auto taken = nightcap::instance::InstanceLock::acquire(studio_front_path(dir));
            if (taken && taken->owned()) {
                front.emplace(std::move(*taken));
                break;
            }
            if (!taken) {
                std::fprintf(stderr, "[nightcap] %s\n", taken.error().message.c_str());
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }
        auto started = nightcap::instance::Channel::start(dir, studio_channel_options());
        if (!started) {
            std::fprintf(stderr, "[nightcap] links opened later will not reach this Studio: %s\n",
                         started.error().message.c_str());
            return;
        }
        // Until the process ends: Studio's exit runs no destructors of ours in order.
        static std::shared_ptr<nightcap::instance::Channel> channel;
        channel = std::move(*started);
        take_links_from(channel);
        std::fputs("[nightcap] the first Studio closed; this one takes its place\n", stderr);
    }).detach();
}

}
