// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

#include "nightcap/perf/game_mode.h"
#include "nightcap/perf/memory_watch.h"

namespace nightcap::perf {

struct LaunchPerformanceOptions {
    int cpu_cores = 0;  // 0 for all of them
    GameModePolicy game_mode = GameModePolicy::kAuto;
    std::int64_t memory_limit_mb = 0;  // 0 for none
    bool mangohud = false;
};

// The CPU limit, GameMode, the memory limit and MangoHud, for as long as this lives. Each says in the log what it did.
class LaunchPerformance {
public:
    // From the game's own process, before the client or Vulkan start: threads inherit the CPU limit, and libgamemode
    // keeps its D-Bus connection. False when the memory limit can't be kept, which must stop the launch.
    bool Start(const LaunchPerformanceOptions& options);

    unsigned cpu_threads() const { return cpu_threads_; }
    bool cpus_limited() const { return cpus_limited_; }

    // While the game runs. A limit that can't start leaves none.
    void SetMemoryLimit(std::int64_t mb);

private:
    void LimitCpus(int cores);
    void StartGameMode(GameModePolicy policy);

    unsigned cpu_threads_ = 0;
    bool cpus_limited_ = false;
    std::optional<GameModeSession> game_mode_;
    std::unique_ptr<MemoryWatch> memory_limit_;
};

// Runs `start` with the calling thread on the CPUs it had before the limit, for a Nightcap started from this one: it
// applies its own settings to those.
void WithCpusBeforeLimit(const std::function<void()>& start);

}
