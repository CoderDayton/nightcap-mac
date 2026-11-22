// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <sys/resource.h>

#include <cerrno>

#include "steps.h"

namespace nightcap::runtime {
namespace {

std::string Seconds(rlim_t limit) { return std::to_string(static_cast<unsigned long long>(limit)) + " s"; }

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
