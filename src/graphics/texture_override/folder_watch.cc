// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "folder_watch.h"

#include <poll.h>
#include <pthread.h>
#include <sys/eventfd.h>
#include <sys/inotify.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>

namespace nightcap::graphics::texture {
namespace {

constexpr std::uint32_t kEvents =
    IN_CLOSE_WRITE | IN_MOVED_TO | IN_MOVED_FROM | IN_DELETE | IN_ATTRIB | IN_DELETE_SELF | IN_MOVE_SELF;
constexpr std::chrono::seconds kRewatchEvery{1};

}

std::unique_ptr<FolderWatch> FolderWatch::Start(const std::filesystem::path& dir, Calls calls) {
    const int inotify = ::inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (inotify < 0) return nullptr;
    const int watch = ::inotify_add_watch(inotify, dir.c_str(), kEvents);
    if (watch < 0) {
        std::fprintf(stderr, "  [texture] cannot watch %s: %s\n", dir.c_str(), std::strerror(errno));
        ::close(inotify);
        return nullptr;
    }
    const int stop = ::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (stop < 0) {
        ::close(inotify);
        return nullptr;
    }
    return std::unique_ptr<FolderWatch>(new FolderWatch(dir, inotify, watch, stop, std::move(calls)));
}

FolderWatch::FolderWatch(std::filesystem::path dir, int inotify, int watch, int stop, Calls calls)
    : dir_(std::move(dir)), inotify_(inotify), watch_(watch), stop_(stop), calls_(std::move(calls)), thread_([this] {
          Run();
      }) {}

FolderWatch::~FolderWatch() {
    const std::uint64_t one = 1;
    [[maybe_unused]] const ssize_t sent = ::write(stop_, &one, sizeof one);
    thread_.join();
    ::close(inotify_);
    ::close(stop_);
}

// A folder that is deleted, moved or replaced loses its watch; Run watches the path again.
void FolderWatch::Drain() {
    alignas(inotify_event) char buffer[4096];
    ssize_t got = 0;
    while ((got = ::read(inotify_, buffer, sizeof buffer)) > 0) {
        for (ssize_t at = 0; at < got;) {
            const auto* event = reinterpret_cast<const inotify_event*>(buffer + at);
            at += static_cast<ssize_t>(sizeof(inotify_event) + event->len);
            if (event->wd != watch_ || (event->mask & (IN_DELETE_SELF | IN_MOVE_SELF | IN_IGNORED)) == 0) continue;
            if ((event->mask & IN_MOVE_SELF) != 0) ::inotify_rm_watch(inotify_, watch_);
            watch_ = -1;
        }
    }
}

void FolderWatch::Run() {
    pthread_setname_np(pthread_self(), "tex-watch");
    using Clock = std::chrono::steady_clock;
    std::optional<Clock::time_point> timed_at;
    if (calls_.timed) timed_at = Clock::now() + calls_.timed_after;
    std::optional<Clock::time_point> settled_at;
    for (;;) {
        std::optional<Clock::time_point> next = settled_at;
        if (timed_at && (!next || *timed_at < *next)) next = timed_at;
        if (watch_ < 0 && (!next || Clock::now() + kRewatchEvery < *next)) next = Clock::now() + kRewatchEvery;
        int timeout = -1;
        if (next) {
            const auto left = std::chrono::ceil<std::chrono::milliseconds>(*next - Clock::now()).count();
            timeout = static_cast<int>(std::max<long long>(left, 0));
        }
        pollfd fds[2] = {{inotify_, POLLIN, 0}, {stop_, POLLIN, 0}};
        if (::poll(fds, 2, timeout) < 0 && errno != EINTR) return;
        if (fds[1].revents != 0) return;
        if (fds[0].revents != 0) {
            Drain();
            settled_at = Clock::now() + calls_.settle;
        }
        if (watch_ < 0) {
            watch_ = ::inotify_add_watch(inotify_, dir_.c_str(), kEvents);
            if (watch_ >= 0) settled_at = Clock::now() + calls_.settle;
        }
        const Clock::time_point now = Clock::now();
        if (settled_at && now >= *settled_at) {
            settled_at.reset();
            calls_.changed();
        }
        if (timed_at && now >= *timed_at) {
            timed_at.reset();
            calls_.timed();
        }
    }
}

}
