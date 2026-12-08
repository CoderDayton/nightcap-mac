// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/runtime/process/launch_policy.h"

#include <utility>

#include "steps.h"

namespace nightcap::runtime {

LaunchPolicyReport ApplyLaunchPolicy() {
    LaunchPolicyReport report;
    LeaveRealTimeScheduling(report);
    RaiseCpuTimeLimit(report);
    ReserveDescriptorTable(report);
    std::string error;
    for (const std::string& name : ClearMimallocEnvironment(&error)) {
        report.notes.push_back("inherited " + name + " cleared before the client's mimalloc reads it");
    }
    if (!error.empty()) report.problems.push_back(std::move(error));
    return report;
}

}
