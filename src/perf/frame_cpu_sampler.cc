// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>

#include "nightcap/perf/trace.h"

namespace nightcap::perf {

bool FrameCpuSampler::Sample(std::uint64_t thread_id, std::uint64_t thread_cpu_ns, std::uint64_t process_cpu_ns,
                             FrameCpuSample* out) {
    const std::lock_guard guard(lock_);
    const bool primed = primed_;
    FrameCpuSample sample;
    if (primed) {
        sample.process_ms =
            process_cpu_ns > process_ns_ ? static_cast<double>(process_cpu_ns - process_ns_) / 1e6 : 0.0;
        sample.has_thread = thread_id == thread_id_ && thread_cpu_ns >= thread_ns_;
        if (sample.has_thread) sample.thread_ms = static_cast<double>(thread_cpu_ns - thread_ns_) / 1e6;
    }
    primed_ = true;
    process_ns_ = std::max(process_ns_, process_cpu_ns);
    thread_id_ = thread_id;
    thread_ns_ = thread_cpu_ns;
    if (primed && out != nullptr) *out = sample;
    return primed;
}

}
