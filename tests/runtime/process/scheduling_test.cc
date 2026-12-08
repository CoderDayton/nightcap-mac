// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <sched.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <thread>

#include "child_check.h"
#include "nightcap/runtime/process/launch_policy.h"

namespace nightcap::runtime {
namespace {

constexpr int kNotPermitted = 77;

int StaysOnBatchScheduling() {
    const sched_param none{};
    if (::sched_setscheduler(0, SCHED_BATCH, &none) != 0) return 10;
    const LaunchPolicyReport report = ApplyLaunchPolicy();
    return ::sched_getscheduler(0) == SCHED_BATCH && report.problems.empty() ? 0 : 11;
}

int LeavesFifoForItselfAndNewThreads() {
    ::alarm(5);
    sched_param lowest{};
    lowest.sched_priority = ::sched_get_priority_min(SCHED_FIFO);
    if (::sched_setscheduler(0, SCHED_FIFO, &lowest) != 0) return errno == EPERM ? kNotPermitted : 10;
    const LaunchPolicyReport report = ApplyLaunchPolicy();
    if (::sched_getscheduler(0) != SCHED_OTHER || !AnyLineHas(report.notes, "SCHED_OTHER")) return 11;
    int thread_policy = -1;
    std::thread([&thread_policy] { thread_policy = ::sched_getscheduler(0); }).join();
    return thread_policy == SCHED_OTHER ? 0 : 12;
}

TEST(LaunchPolicyTest, KeepsOrdinaryScheduling) { NIGHTCAP_EXPECT_IN_CHILD(StaysOnBatchScheduling); }

TEST(LaunchPolicyTest, DemotesRealTimeSchedulingForEveryLaterThread) {
    const pid_t child = ::fork();
    ASSERT_GE(child, 0);
    if (child == 0) std::_Exit(LeavesFifoForItselfAndNewThreads());
    int status = 0;
    ASSERT_EQ(::waitpid(child, &status, 0), child);
    ASSERT_TRUE(WIFEXITED(status));
    if (WEXITSTATUS(status) == kNotPermitted) {
        GTEST_SKIP() << "real-time scheduling needs CAP_SYS_NICE or RLIMIT_RTPRIO";
    }
    EXPECT_EQ(WEXITSTATUS(status), 0);
}

}
}
