// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/runtime/launch_policy.h"

#include <sched.h>
#include <strings.h>
#include <sys/resource.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

extern char** environ;

namespace nightcap::runtime {
namespace {

constexpr std::string_view kMimallocPrefix = "MIMALLOC_";

std::string seconds(rlim_t value) { return std::to_string(static_cast<unsigned long long>(value)) + " s"; }

std::string errno_text(int error) { return std::strerror(error); }

void lift_cpu_limit(LaunchPolicyReport& report) {
  rlimit cpu{};
  if (getrlimit(RLIMIT_CPU, &cpu) != 0) {
    report.problems.push_back("cannot read the CPU-time limit: " + errno_text(errno));
    return;
  }
  if (cpu.rlim_cur == cpu.rlim_max) {
    if (cpu.rlim_max != RLIM_INFINITY) {
      report.problems.push_back("the launcher caps this process at " + seconds(cpu.rlim_max) +
                                " of CPU time; it ends with SIGXCPU then");
    }
    return;
  }
  const rlim_t inherited = cpu.rlim_cur;
  cpu.rlim_cur = cpu.rlim_max;
  if (setrlimit(RLIMIT_CPU, &cpu) != 0) {
    report.problems.push_back("cannot lift the inherited soft CPU-time limit of " + seconds(inherited) + ": " +
                              errno_text(errno));
    return;
  }
  if (cpu.rlim_max == RLIM_INFINITY) {
    report.notes.push_back("inherited soft CPU-time limit of " + seconds(inherited) + " lifted");
  } else {
    report.problems.push_back("inherited soft CPU-time limit of " + seconds(inherited) + " raised to the hard limit; " +
                              "the launcher still caps this process at " + seconds(cpu.rlim_max) + " of CPU time");
  }
}

void demote_real_time(LaunchPolicyReport& report) {
  const int policy = sched_getscheduler(0);
  if (policy < 0) {
    report.problems.push_back("cannot read the scheduling policy: " + errno_text(errno));
    return;
  }
  const int reset_on_fork = policy & SCHED_RESET_ON_FORK;
  const int base = policy & ~SCHED_RESET_ON_FORK;
  if (base != SCHED_FIFO && base != SCHED_RR && base != SCHED_DEADLINE) return;
  const sched_param parameters{};
  if (sched_setscheduler(0, SCHED_OTHER | reset_on_fork, &parameters) != 0) {
    report.problems.push_back("cannot leave inherited real-time scheduling (policy " + std::to_string(base) +
                              "): " + errno_text(errno) + "; RLIMIT_RTTIME may end the game with SIGXCPU");
    return;
  }
  report.notes.push_back("inherited real-time scheduling (policy " + std::to_string(base) + ") moved to SCHED_OTHER");
}

}

std::vector<std::string> ClearMimallocEnvironment(std::string* error) {
  if (error != nullptr) error->clear();
  const char* keep = std::getenv(kKeepMimallocVariable.data());
  if (keep != nullptr && std::strcmp(keep, "1") == 0) return {};
  std::vector<std::string> names;
  for (char** entry = environ; entry != nullptr && *entry != nullptr; ++entry) {
    const std::size_t length = std::strcspn(*entry, "=");
    if (length > kMimallocPrefix.size() && strncasecmp(*entry, kMimallocPrefix.data(), kMimallocPrefix.size()) == 0) {
      names.emplace_back(*entry, length);
    }
  }
  std::vector<std::string> cleared;
  for (const std::string& name : names) {
    if (unsetenv(name.c_str()) != 0) {
      if (error != nullptr) *error = "cannot clear " + name + ": " + errno_text(errno);
      break;
    }
    cleared.push_back(name);
  }
  return cleared;
}

LaunchPolicyReport ApplyLaunchPolicy() {
  LaunchPolicyReport report;
  demote_real_time(report);
  lift_cpu_limit(report);
  std::string error;
  for (const std::string& name : ClearMimallocEnvironment(&error)) {
    report.notes.push_back("inherited " + name + " cleared before the client's mimalloc reads it");
  }
  if (!error.empty()) report.problems.push_back(error);
  return report;
}

}
