// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <fcntl.h>
#include <signal.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

#include "child_check.h"
#include "nightcap/runtime/process/launch_policy.h"

namespace nightcap::runtime {
namespace {

int BurnsPastALiftedSoftLimit() {
    ::alarm(15);
    const rlimit one_second{1, RLIM_INFINITY};
    if (::setrlimit(RLIMIT_CPU, &one_second) != 0) return 10;
    const LaunchPolicyReport report = ApplyLaunchPolicy();
    rlimit now{};
    if (::getrlimit(RLIMIT_CPU, &now) != 0 || now.rlim_cur != RLIM_INFINITY) return 11;
    for (timespec used{}; used.tv_sec < 2;) {
        if (::clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &used) != 0) return 12;
    }
    const bool reported = AnyLineHas(report.notes, "soft CPU-time limit of 1 s lifted") && report.problems.empty();
    return reported ? 0 : 13;
}

int StopsAtAFiniteHardLimit() {
    const rlimit finite{30, 60};
    if (::setrlimit(RLIMIT_CPU, &finite) != 0) return 10;
    const LaunchPolicyReport report = ApplyLaunchPolicy();
    rlimit now{};
    if (::getrlimit(RLIMIT_CPU, &now) != 0 || now.rlim_cur != 60 || now.rlim_max != 60) return 11;
    return AnyLineHas(report.problems, "60 s of CPU time") ? 0 : 12;
}

int KeepsTheWatchdogAndItsSignal() {
    const rlimit watchdog{100000, 200000};
    if (::setrlimit(RLIMIT_RTTIME, &watchdog) != 0) return 10;
    if (::signal(SIGXCPU, SIG_DFL) == SIG_ERR) return 11;
    (void)ApplyLaunchPolicy();
    rlimit now{};
    if (::getrlimit(RLIMIT_RTTIME, &now) != 0) return 12;
    if (now.rlim_cur != watchdog.rlim_cur || now.rlim_max != watchdog.rlim_max) return 12;
    struct sigaction handler{};
    if (::sigaction(SIGXCPU, nullptr, &handler) != 0 || handler.sa_handler != SIG_DFL) return 12;
    return 0;
}

int OpenDescriptors() {
    int open = 0;
    for (int fd = 0; fd < 8192; ++fd) open += ::fcntl(fd, F_GETFD) != -1 ? 1 : 0;
    return open;
}

// Growing the fd table in a threaded process waits out an RCU grace period,
// about 10 ms each time it doubles; grown at launch, no later open waits.
int OpensFdsWithoutGrowingTheTable() {
    ::alarm(15);
    const int before = OpenDescriptors();
    (void)ApplyLaunchPolicy();
    if (OpenDescriptors() != before) return 10;
    std::atomic<bool> stop{false};
    std::thread other([&] {
        while (!stop) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    });
    std::vector<int> fds;
    double worst_ms = 0;
    for (int i = 0; i < 600; ++i) {
        const auto start = std::chrono::steady_clock::now();
        const int fd = ::fcntl(0, F_DUPFD_CLOEXEC, 0);
        worst_ms = std::max(
            worst_ms, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
        if (fd < 0) break;
        fds.push_back(fd);
    }
    stop = true;
    other.join();
    for (const int fd : fds) ::close(fd);
    if (fds.size() != 600) return 11;
    return worst_ms < 2.0 ? 0 : 12;
}

TEST(LaunchPolicyTest, ReservesTheFdTableSoLaterOpensDoNotStall) {
    rlimit files{};
    ASSERT_EQ(::getrlimit(RLIMIT_NOFILE, &files), 0);
    if (files.rlim_cur < 1024) GTEST_SKIP() << "needs an fd limit of at least 1024";
    if (::fcntl(0, F_GETFD) == -1) GTEST_SKIP() << "needs stdin open";
    NIGHTCAP_EXPECT_IN_CHILD(OpensFdsWithoutGrowingTheTable);
}

TEST(LaunchPolicyTest, LiftsAnInheritedSoftCpuLimitBeforeItKills) {
    rlimit inherited{};
    ASSERT_EQ(::getrlimit(RLIMIT_CPU, &inherited), 0);
    if (inherited.rlim_max != RLIM_INFINITY) GTEST_SKIP() << "needs an unlimited CPU hard limit";
    NIGHTCAP_EXPECT_IN_CHILD(BurnsPastALiftedSoftLimit);
}

TEST(LaunchPolicyTest, RaisesTheSoftLimitToAFiniteHardOneAndSaysSo) {
    NIGHTCAP_EXPECT_IN_CHILD(StopsAtAFiniteHardLimit);
}

TEST(LaunchPolicyTest, LeavesTheRealTimeWatchdogAndSignalsAlone) {
    NIGHTCAP_EXPECT_IN_CHILD(KeepsTheWatchdogAndItsSignal);
}

}
}
