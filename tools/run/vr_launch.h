// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <filesystem>

#include "nightcap/config/settings.h"
#include "vr_flags.h"

namespace nightcap::run {

// Decides VR for this launch from vr.mode. In VR it opens the headset and
// sets up Vulkan, the client patches and the present hook; false means the
// desktop. Before client code runs.
bool StartVr(const config::VrSettings& settings, std::uintptr_t header_address, bool headless);
// The VR settings a running headset follows; nothing without one.
void TuneVr(const config::VrSettings& settings);

// The client in `bundle` opens its flat app's place, with a white sky. In VR it
// gets the VR home it also ships, which its VR app's scripts expect.
void UseVrHome(const std::filesystem::path& bundle);

}
