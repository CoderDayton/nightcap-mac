// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <sched.h>

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/perf/game_mode.h"

namespace nightcap::perf {

struct HostCpu {
    int id = 0;
    std::int64_t max_khz = 0;  // 0 when the host doesn't say
    int sibling = 0;           // 0 for a core's first thread, 1 for its SMT sibling
};

// Up to `count` of `allowed`: fastest first, so performance cores before efficiency cores, and one thread on every
// core before any core's second thread.
cpu_set_t PickCpus(const cpu_set_t& allowed, std::span<const HostCpu> cpus, int count);

std::vector<HostCpu> ReadHostCpus(const cpu_set_t& allowed);

struct CpuLimit {
    cpu_set_t kept{};
    int count = 0;
    int of = 0;
    cpu_set_t from{};  // the set before the limit
};

// Threads started later inherit the set, so this covers the whole game when it runs before the client loads.
Result<CpuLimit> LimitProcessCpus(int count);
Result<CpuLimit> LimitProcessCpus(int count, const CpuAffinity& affinity, std::span<const HostCpu> cpus);

// Runs `start` with the calling thread on `set`, then puts the thread's own set back. A process forked inside gets
// `set`, as a forked child keeps the forking thread's CPUs.
void WithThreadCpus(const cpu_set_t& set, const std::function<void()>& start);

std::string CpuListText(const cpu_set_t& set);

}  // namespace nightcap::perf
