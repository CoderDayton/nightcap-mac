// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <memory>

#include "nightcap/config/settings.h"
#include "nightcap/perf/launch_performance.h"
#include "nightcap/runtime/paths.h"
#include "nightcap/session/game_watch.h"

namespace nightcap::run {

std::unique_ptr<session::GameWatch> watch_game(const config::Settings& settings, const runtime::Paths& paths,
                                               const std::filesystem::path& bundle, bool headless);

// Settings saved while the game runs, on the config thread; none of them touches a frame.
void apply_live_settings(const config::Settings& before, const config::Settings& after,
                         perf::LaunchPerformance& performance, session::GameWatch& watch);

}
