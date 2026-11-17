// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_RUNTIME_LAUNCH_POLICY_H_
#define NIGHTCAP_RUNTIME_LAUNCH_POLICY_H_

#include <string>
#include <string_view>
#include <vector>

namespace nightcap::runtime {

inline constexpr std::string_view kKeepMimallocVariable = "NIGHTCAP_KEEP_MIMALLOC_ENV";

struct LaunchPolicyReport {
  std::vector<std::string> notes;
  std::vector<std::string> problems;
};

std::vector<std::string> ClearMimallocEnvironment(std::string* error);

LaunchPolicyReport ApplyLaunchPolicy();

}

#endif
