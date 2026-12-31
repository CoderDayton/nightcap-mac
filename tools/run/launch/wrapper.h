// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <optional>

#include "nightcap/runtime/env.h"
#include "nightcap/runtime/paths.h"

namespace nightcap::run {

// Local proxy tools read the environment a process started with, and some kill and relaunch a game without it.
void restart_with_local_proxy(const runtime::ProcessEnvironment& environment, const runtime::Paths& paths, char** argv);

// Starts the game again through launch.wrapper and with launch.environment. Returns this process's exit status when it
// did; nullopt starts the game here.
std::optional<int> run_launch_options(const runtime::ProcessEnvironment& environment, const runtime::Paths& paths,
                                      int argc, char** argv);

}
