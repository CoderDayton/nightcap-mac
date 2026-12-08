// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace nightcap::runtime {

inline constexpr std::string_view kKeepMimallocVariable = "NIGHTCAP_KEEP_MIMALLOC_ENV";

struct LaunchPolicyReport {
    std::vector<std::string> notes;
    std::vector<std::string> problems;
};

LaunchPolicyReport ApplyLaunchPolicy();
std::vector<std::string> ClearMimallocEnvironment(std::string* error);

}
