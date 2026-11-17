// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/runtime/launch_policy.h"

#include <gtest/gtest.h>
#include <sched.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

namespace nightcap::runtime {
namespace {

bool mentions(const std::vector<std::string>& lines, std::string_view text) {
  return std::any_of(lines.begin(), lines.end(),
                     [text](const std::string& line) { return line.find(text) != std::string::npos; });
}

int lifts_soft_cpu_limit() {
  alarm(15);
  const rlimit soft{1, RLIM_INFINITY};
  if (setrlimit(RLIMIT_CPU, &soft) != 0) return 10;
  const LaunchPolicyReport report = ApplyLaunchPolicy();
  rlimit actual{};
  if (getrlimit(RLIMIT_CPU, &actual) != 0 || actual.rlim_cur != RLIM_INFINITY) return 11;
  timespec used{};
  do {
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &used) != 0) return 12;
  } while (used.tv_sec < 2);
  return mentions(report.notes, "soft CPU-time limit of 1 s lifted") && report.problems.empty() ? 0 : 13;
}

int raises_to_finite_hard_limit() {
  const rlimit limit{30, 60};
  if (setrlimit(RLIMIT_CPU, &limit) != 0) return 10;
  const LaunchPolicyReport report = ApplyLaunchPolicy();
  rlimit actual{};
  if (getrlimit(RLIMIT_CPU, &actual) != 0 || actual.rlim_cur != 60 || actual.rlim_max != 60) return 11;
  return mentions(report.problems, "60 s of CPU time") ? 0 : 12;
}

int leaves_watchdog_and_signals() {
  const rlimit limit{100000, 200000};
  if (setrlimit(RLIMIT_RTTIME, &limit) != 0) return 10;
  if (signal(SIGXCPU, SIG_DFL) == SIG_ERR) return 11;
  (void)ApplyLaunchPolicy();
  rlimit actual{};
  struct sigaction action{};
  if (getrlimit(RLIMIT_RTTIME, &actual) != 0 || actual.rlim_cur != limit.rlim_cur || actual.rlim_max != limit.rlim_max ||
      sigaction(SIGXCPU, nullptr, &action) != 0 || action.sa_handler != SIG_DFL) {
    return 12;
  }
  return 0;
}

int keeps_ordinary_scheduling() {
  const sched_param parameters{};
  if (sched_setscheduler(0, SCHED_BATCH, &parameters) != 0) return 10;
  const LaunchPolicyReport report = ApplyLaunchPolicy();
  return sched_getscheduler(0) == SCHED_BATCH && report.problems.empty() ? 0 : 11;
}

int clears_mimalloc_only() {
  unsetenv(kKeepMimallocVariable.data());
  if (setenv("MIMALLOC_ARENA_RESERVE", "0", 1) != 0 || setenv("mimalloc_verbose", "1", 1) != 0 ||
      setenv("Mimalloc_Purge_Delay", "0", 1) != 0 || setenv("NIGHTCAP_KEEP_ME", "1", 1) != 0 ||
      setenv("MIMALLOCX", "1", 1) != 0) {
    return 10;
  }
  const LaunchPolicyReport report = ApplyLaunchPolicy();
  if (std::getenv("MIMALLOC_ARENA_RESERVE") != nullptr || std::getenv("mimalloc_verbose") != nullptr ||
      std::getenv("Mimalloc_Purge_Delay") != nullptr) {
    return 11;
  }
  if (std::getenv("NIGHTCAP_KEEP_ME") == nullptr || std::getenv("MIMALLOCX") == nullptr) return 12;
  return mentions(report.notes, "MIMALLOC_ARENA_RESERVE") ? 0 : 13;
}

int keeps_mimalloc_when_asked() {
  if (setenv(kKeepMimallocVariable.data(), "1", 1) != 0 || setenv("MIMALLOC_VERBOSE", "1", 1) != 0) return 10;
  std::string error;
  const std::vector<std::string> cleared = ClearMimallocEnvironment(&error);
  return cleared.empty() && error.empty() && std::getenv("MIMALLOC_VERBOSE") != nullptr ? 0 : 11;
}

TEST(LaunchPolicyTest, LiftsAnInheritedSoftCpuLimitBeforeItKills) {
  rlimit limit{};
  ASSERT_EQ(getrlimit(RLIMIT_CPU, &limit), 0);
  if (limit.rlim_max != RLIM_INFINITY) GTEST_SKIP() << "needs an unlimited CPU hard limit";
  EXPECT_EXIT(std::_Exit(lifts_soft_cpu_limit()), ::testing::ExitedWithCode(0), "");
}

TEST(LaunchPolicyTest, RaisesTheSoftLimitToAFiniteHardOneAndSaysSo) {
  EXPECT_EXIT(std::_Exit(raises_to_finite_hard_limit()), ::testing::ExitedWithCode(0), "");
}

TEST(LaunchPolicyTest, LeavesTheRealTimeWatchdogAndSignalsAlone) {
  EXPECT_EXIT(std::_Exit(leaves_watchdog_and_signals()), ::testing::ExitedWithCode(0), "");
}

TEST(LaunchPolicyTest, KeepsOrdinaryScheduling) {
  EXPECT_EXIT(std::_Exit(keeps_ordinary_scheduling()), ::testing::ExitedWithCode(0), "");
}

TEST(LaunchPolicyTest, DemotesRealTimeSchedulingForEveryLaterThread) {
  const pid_t child = fork();
  ASSERT_GE(child, 0);
  if (child == 0) {
    alarm(5);
    sched_param parameters{};
    parameters.sched_priority = sched_get_priority_min(SCHED_FIFO);
    if (sched_setscheduler(0, SCHED_FIFO, &parameters) != 0) std::_Exit(errno == EPERM ? 77 : 10);
    const LaunchPolicyReport report = ApplyLaunchPolicy();
    if (sched_getscheduler(0) != SCHED_OTHER || !mentions(report.notes, "SCHED_OTHER")) std::_Exit(11);
    int worker = -1;
    std::thread([&worker] { worker = sched_getscheduler(0); }).join();
    std::_Exit(worker == SCHED_OTHER ? 0 : 12);
  }
  int status = 0;
  ASSERT_EQ(waitpid(child, &status, 0), child);
  ASSERT_TRUE(WIFEXITED(status));
  if (WEXITSTATUS(status) == 77) GTEST_SKIP() << "real-time scheduling needs CAP_SYS_NICE or RLIMIT_RTPRIO";
  EXPECT_EQ(WEXITSTATUS(status), 0);
}

TEST(LaunchPolicyTest, ClearsMimallocVariablesInAnyCaseAndNothingElse) {
  EXPECT_EXIT(std::_Exit(clears_mimalloc_only()), ::testing::ExitedWithCode(0), "");
}

TEST(LaunchPolicyTest, KeepsMimallocVariablesWhenAsked) {
  EXPECT_EXIT(std::_Exit(keeps_mimalloc_when_asked()), ::testing::ExitedWithCode(0), "");
}

}
}
