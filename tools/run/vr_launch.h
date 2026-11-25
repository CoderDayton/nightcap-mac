// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "nightcap/config/settings.h"

namespace nightcap::run {

// Decides VR for this launch from vr.mode. In VR it opens the headset and
// sets up Vulkan, the client patches and the present hook; false means the
// desktop. Before client code runs.
bool StartVr(const config::VrSettings& settings, std::uintptr_t header_address, bool headless);

// The floating toolbar's flags, each unless `json` (fflags.json merged) sets it.
std::string AddVrFlags(std::string_view json, bool spatial_toolbar);

}
