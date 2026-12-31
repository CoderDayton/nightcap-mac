// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace nightcap::run {

// Apply launch defaults without replacing values from fflags.json.
std::string AddLaunchFlags(std::string_view json, bool high_dpi);

// The ClientAppSettings a Studio launch uses. Its menus take several of its frames to open, so on a screen faster
// than Studio's own 60 it runs at `display_hz` (0 when unknown), unless `saved_cap` holds a rate the user picked.
// `chosen_cap`, studio.frame_rate_limit as a number, beats both. `mac_title_bar` has Studio draw its own. The flags in
// `user`, from Studio's fflags.json, beat all of these.
std::string StudioLaunchFlags(double display_hz = 0, std::optional<long long> saved_cap = std::nullopt,
                              std::optional<int> chosen_cap = std::nullopt, bool mac_title_bar = false,
                              std::string_view user = "{}");

}
