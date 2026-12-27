// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace nightcap::run {

// `json` (fflags.json merged) with the flags every desktop launch sets; a value
// `json` already has stays.
std::string AddLaunchFlags(std::string_view json);

// The ClientAppSettings a Studio launch uses. Its menus take several of its frames to open, so on a screen faster
// than Studio's own 60 it runs at `display_hz` (0 when unknown), unless `saved_cap` holds a rate the user picked.
// `chosen_cap`, studio.frame_rate_limit as a number, beats both.
std::string StudioLaunchFlags(double display_hz = 0, std::optional<long long> saved_cap = std::nullopt,
                              std::optional<int> chosen_cap = std::nullopt);

}
