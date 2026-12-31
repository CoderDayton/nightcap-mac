// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>

// Studio's Mach messaging runs in a process of its own: no window carries it for the others, so any of them can close
// or crash.
namespace nightcap::run {

// Set in that process to the starter's pipe.
inline constexpr const char* kStudioHubVariable = "NIGHTCAP_STUDIO_HUB";

// Starts it and waits until it takes connections. False leaves this process to host them.
bool start_studio_hub(const std::string& program);

// That process: serves the instance folder's windows until the last has closed.
int run_studio_hub(int ready);

}
