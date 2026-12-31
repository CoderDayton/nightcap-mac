// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "launch/performance.h"

#include <cstdio>

#include "nightcap/darwin/core_pinning.h"
#include "nightcap/darwin/forcefeedback.h"

namespace nightcap::run {

bool start_performance(const nightcap::config::Settings& settings, nightcap::perf::LaunchPerformance& running) {
    const nightcap::config::PerformanceSettings& performance = settings.performance;
    nightcap::perf::LaunchPerformanceOptions options;
    options.cpu_cores = static_cast<int>(performance.cpu_cores);
    if (performance.gamemode == nightcap::config::GameMode::kOff)
        options.game_mode = nightcap::perf::GameModePolicy::kOff;
    options.memory_limit_mb = performance.memory_limit_mb;
    options.mangohud = performance.mangohud;
    if (!running.Start(options)) return false;
    if (running.cpus_limited()) nightcap::darwin::SetReportedCpuLimit(static_cast<int>(running.cpu_threads()));
    using Encode = nightcap::config::EncodeThread;
    const bool encode_thread = performance.encode_thread == Encode::kOn ||
                               (performance.encode_thread == Encode::kAuto && running.cpu_threads() >= 4);
    nightcap::darwin::set_metal_encode_thread(encode_thread);
    std::fprintf(stderr, "[nightcap] Metal encode thread: %s (%u CPU threads)\n", encode_thread ? "on" : "off",
                 running.cpu_threads());
    return true;
}

}
