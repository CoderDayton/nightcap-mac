// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>
#include <optional>

#include "launch/session.h"
#include "launch/start.h"
#include "nightcap/diagnostics/crash_report.h"
#include "nightcap/perf/launch_performance.h"
#include "nightcap/runtime/process/launch_policy.h"
#include "nightcap/session/game_watch.h"
#include "nightcap/session/live_config.h"

namespace nightcap::run {

// What lasts until the client ends. The order matters: the last member stops first.
struct Running {
    // Unset in a child, which has its parent's.
    std::optional<Session> session;
    diagnostics::ExitReport exit_report;
    perf::LaunchPerformance performance;
    std::unique_ptr<nightcap::session::GameWatch> game_watch;
    // After what it changes.
    std::unique_ptr<nightcap::session::LiveConfig> live_config;
};

// Both return an exit status when the launch must stop.
std::optional<int> join_parent(const Start& start, Running& running, const runtime::LaunchPolicyReport& policy);
std::optional<int> begin_session(Start& start, Running& running, const runtime::LaunchPolicyReport& policy);

// Saves what the client leaves in memory, and reports how it ended.
void on_client_exit(int status);

}
