// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstring>
#include <string>

#include "nightcap/runtime/process/launch_policy.h"

namespace nightcap::runtime {

inline std::string ErrnoText(int error) { return std::strerror(error); }

void LeaveRealTimeScheduling(LaunchPolicyReport& report);
void RaiseCpuTimeLimit(LaunchPolicyReport& report);
void ReserveDescriptorTable(LaunchPolicyReport& report);

}
