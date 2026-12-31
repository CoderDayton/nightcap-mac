// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/instance/spawn.h"

namespace nightcap::run {

// Takes what the Nightcap outside the launch options handed over, and keeps it from what this one starts.
void take_launch_handoff(int& argc, char**& argv);
bool launch_wrapped();

instance::LaunchCommand& this_launch();
// A join link's restart gets the environment as it is now.
void keep_launch_environment();
std::string self_program();

void quit_app();
Result<void> restart_self();
bool restarting();
// The client starting itself again for a join link, which Nightcap does instead.
bool keep_relaunch_link(const std::vector<std::string>& arguments);

}
