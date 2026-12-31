// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <optional>

#include "nightcap/config/settings.h"
#include "nightcap/runtime/cli/options.h"
#include "nightcap/runtime/env.h"
#include "nightcap/runtime/paths.h"

namespace nightcap::run {

// Replaces this process with the Settings window. Returns only on failure.
int open_launcher(const runtime::Environment& environment, const runtime::Paths& paths, runtime::LauncherPage page);

// Unset when the window can't be shown; an unreadable config leaves the problem for the game to report.
std::optional<config::Settings> launcher_settings(const runtime::Environment& environment, const runtime::Paths& paths);

// A plain start from the app menu opens the launcher unless launcher.open_game_directly is on.
bool opens_launcher(const runtime::CommandLineOptions& command, const runtime::Environment& environment,
                    const runtime::Paths& paths);

int set_up_desktop(const runtime::Environment& environment, const runtime::Paths& paths,
                   const runtime::CommandLineOptions& command);

// An AppImage asks once to join the app menu, then keeps its entry in step
// with runtime.app_menu_entry and with where the AppImage now is.
void sync_app_menu(const runtime::Environment& environment, const runtime::Paths& paths, config::Settings& settings,
                   bool headless);

}
