// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <fcntl.h>
#include <sys/resource.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>

#include "steps.h"

namespace nightcap::runtime {
namespace {

std::string Seconds(rlim_t limit) { return std::to_string(static_cast<unsigned long long>(limit)) + " s"; }

// About 32 KB of kernel table, beyond what the client and the GPU driver
// keep open.
constexpr rlim_t kReservedDescriptors = 4096;

}

void ReserveDescriptorTable(LaunchPolicyReport& report) {
    // The kernel grows the fd table by doubling, and in a threaded process
    // each growth waits out an RCU grace period: 5-15 ms on whichever thread
    // opened the fd, often the render thread in the driver's acquire. With one
    // thread it costs nothing, and the table never shrinks.
    rlimit limit{};
    if (::getrlimit(RLIMIT_NOFILE, &limit) != 0) return;
    const rlim_t size = std::min(kReservedDescriptors, limit.rlim_cur);
    if (size < 2) return;
    const int source = ::open("/dev/null", O_RDONLY | O_CLOEXEC);
    if (source < 0) {
        report.problems.push_back("cannot reserve the fd table: " + ErrnoText(errno));
        return;
    }
    // The lowest free fd at or above the top: never one already in use.
    const int top = ::fcntl(source, F_DUPFD_CLOEXEC, static_cast<int>(size - 1));
    const int error = errno;
    if (top >= 0) ::close(top);
    ::close(source);
    if (top < 0) report.problems.push_back("cannot reserve the fd table: " + ErrnoText(error));
}

void RaiseCpuTimeLimit(LaunchPolicyReport& report) {
    rlimit limit{};
    if (::getrlimit(RLIMIT_CPU, &limit) != 0) {
        report.problems.push_back("cannot read the CPU-time limit: " + ErrnoText(errno));
        return;
    }
    const bool capped = limit.rlim_max != RLIM_INFINITY;
    const std::string cap = "the launcher caps this process at " + Seconds(limit.rlim_max) + " of CPU time";
    if (limit.rlim_cur == limit.rlim_max) {
        if (capped) report.problems.push_back(cap + "; it ends with SIGXCPU then");
        return;
    }
    const std::string soft = "inherited soft CPU-time limit of " + Seconds(limit.rlim_cur);
    limit.rlim_cur = limit.rlim_max;
    if (::setrlimit(RLIMIT_CPU, &limit) != 0) {
        report.problems.push_back("cannot lift the " + soft + ": " + ErrnoText(errno));
    } else if (capped) {
        report.problems.push_back(soft + " raised to the hard limit; the launcher still caps this process at " +
                                  Seconds(limit.rlim_max) + " of CPU time");
    } else {
        report.notes.push_back(soft + " lifted");
    }
}

}
