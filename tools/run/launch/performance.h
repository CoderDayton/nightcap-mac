// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "nightcap/config/settings.h"
#include "nightcap/perf/launch_performance.h"

namespace nightcap::run {

// The saved performance settings and Metal's encode thread, before the client starts. False when the launch must stop.
bool start_performance(const config::Settings& settings, perf::LaunchPerformance& running);

}
