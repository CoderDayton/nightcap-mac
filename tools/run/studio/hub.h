// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>

#include "nightcap/instance/instance_dir.h"

// Studio's Mach messaging runs in a process of its own: no window carries it for the others, so any of them can close
// or crash.
namespace nightcap::run {

// Set in that process to the starter's pipe, then " restored" if it takes over from one that died.
inline constexpr const char* kStudioHubVariable = "NIGHTCAP_STUDIO_HUB";

// Starts it and waits until it takes connections. False leaves this process to host them.
bool start_studio_hub(const std::string& program);

// For each process that links to it: whenever that process dies while a Studio is open, one of them starts another and
// all of them carry on with it.
void keep_studio_hub(const std::string& program, const instance::InstanceDir& dir);

// That process: serves the instance folder's windows until the last has closed.
int run_studio_hub(const std::string& variable);

}
