// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/perf/launch_performance.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <thread>

#include "nightcap/perf/cpu_cores.h"

namespace nightcap::perf {
namespace {

cpu_set_t g_cpus_before_limit;
std::atomic<bool> g_cpus_limited{false};

Result<std::unique_ptr<MemoryWatch>> watch_memory(std::int64_t mb) {
    auto watch = std::make_unique<MemoryWatch>();
    if (const auto started = watch->start(static_cast<std::uint64_t>(mb) << 20); !started) {
        return fail(started.error().message);
    }
    return watch;
}

}

void LaunchPerformance::LimitCpus(int cores) {
    const auto limit = LimitProcessCpus(cores);
    if (!limit) {
        std::fprintf(stderr, "[nightcap] CPU cores: not limited: %s\n", limit.error().message.c_str());
        return;
    }
    g_cpus_before_limit = limit->from;
    g_cpus_limited.store(true, std::memory_order_release);
    cpus_limited_ = true;
    cpu_threads_ = static_cast<unsigned>(limit->count);
    std::fprintf(stderr, "[nightcap] CPU cores: %d of %d (%s)\n", limit->count, limit->of,
                 CpuListText(limit->kept).c_str());
}

void LaunchPerformance::StartGameMode(GameModePolicy policy) {
    game_mode_.emplace(GameModeSession::start(policy));
    switch (game_mode_->state()) {
    case GameModeState::kActive: std::fputs("[nightcap] GameMode: performance request active\n", stderr); break;
    case GameModeState::kAlreadyActive:
        std::fputs("[nightcap] GameMode: already active for this process\n", stderr);
        break;
    case GameModeState::kDeclinedCorePinning:
        if (game_mode_->owns_request()) {
            std::fputs(
                "[nightcap] GameMode: changed which CPUs Nightcap runs on and could not be released. Set "
                "pin_cores=no in ~/.config/gamemode.ini to avoid the pinning\n",
                stderr);
            break;
        }
        std::fputs(
            "[nightcap] GameMode: released, since it changed which CPUs Nightcap runs on. Set pin_cores=no in "
            "~/.config/gamemode.ini to keep it\n",
            stderr);
        break;
    case GameModeState::kRequestFailed:
        std::fprintf(stderr, "[nightcap] GameMode: request failed: %s\n", game_mode_->detail().c_str());
        break;
    default: break;
    }
}

bool LaunchPerformance::Start(const LaunchPerformanceOptions& options) {
    cpu_threads_ = std::thread::hardware_concurrency();
    // First, so GameMode, core pinning and every thread the client starts stay inside the set.
    if (options.cpu_cores > 0) LimitCpus(options.cpu_cores);
    StartGameMode(options.game_mode);
    if (options.memory_limit_mb > 0) {
        auto watch = watch_memory(options.memory_limit_mb);
        if (!watch) {
            std::fprintf(stderr, "nightcap: memory limit: %s\n", watch.error().message.c_str());
            return false;
        }
        memory_limit_ = std::move(*watch);
        std::fprintf(stderr, "[nightcap] memory limit: RSS+swap watchdog at %lld MiB\n",
                     static_cast<long long>(options.memory_limit_mb));
    }
    // MangoHud's Vulkan layer is implicit, enabled by this variable; OpenGL needs
    // its preload, which only a launch under `mangohud` gives.
    if (options.mangohud) setenv("MANGOHUD", "1", 0);
    return true;
}

void LaunchPerformance::SetMemoryLimit(std::int64_t mb) {
    if (memory_limit_) memory_limit_->stop();
    memory_limit_.reset();
    if (mb <= 0) {
        std::fputs("[nightcap] memory limit: off\n", stderr);
        return;
    }
    auto watch = watch_memory(mb);
    if (!watch) {
        std::fprintf(stderr, "[nightcap] memory limit: %s\n", watch.error().message.c_str());
        return;
    }
    memory_limit_ = std::move(*watch);
    std::fprintf(stderr, "[nightcap] memory limit: %lld MiB\n", static_cast<long long>(mb));
}

void WithCpusBeforeLimit(const std::function<void()>& start) {
    if (g_cpus_limited.load(std::memory_order_acquire)) {
        WithThreadCpus(g_cpus_before_limit, start);
    } else {
        start();
    }
}

}
