// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace nightcap::run {

// `json` (fflags.json merged) with what VR adds. A flag `json` already sets
// stays, as do the app policy's own entries; only the frame throttle and the
// side panel are always off. `spatial_toolbar` adds the floating toolbar.
std::string AddVrFlags(std::string_view json, bool spatial_toolbar);

// Every flag AddVrFlags can set: the client must be told to accept each.
std::vector<std::string_view> VrFlagNames();

}
