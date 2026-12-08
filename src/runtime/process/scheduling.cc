// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <sched.h>

#include <cerrno>

#include "steps.h"

namespace nightcap::runtime {
namespace {

bool IsRealTime(int policy) { return policy == SCHED_FIFO || policy == SCHED_RR || policy == SCHED_DEADLINE; }

}

void LeaveRealTimeScheduling(LaunchPolicyReport& report) {
    const int inherited = ::sched_getscheduler(0);
    if (inherited < 0) {
        report.problems.push_back("cannot read the scheduling policy: " + ErrnoText(errno));
        return;
    }
    const int policy = inherited & ~SCHED_RESET_ON_FORK;
    if (!IsRealTime(policy)) return;
    const std::string name = "(policy " + std::to_string(policy) + ")";
    const sched_param normal{};
    if (::sched_setscheduler(0, SCHED_OTHER | (inherited & SCHED_RESET_ON_FORK), &normal) != 0) {
        report.problems.push_back("cannot leave inherited real-time scheduling " + name + ": " + ErrnoText(errno) +
                                  "; RLIMIT_RTTIME may end the game with SIGXCPU");
        return;
    }
    report.notes.push_back("inherited real-time scheduling " + name + " moved to SCHED_OTHER");
}

}
