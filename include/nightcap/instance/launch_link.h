// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace nightcap::instance {

inline constexpr std::size_t kMaximumLaunchLinkBytes = 64 * 1024;

bool is_roblox_launch_link(std::string_view text);
// An absolute path to a file type Roblox Studio opens, .rbxl or .rbxlx.
bool is_roblox_place_path(std::string_view text);
// The browser's answer to Studio's "Login via Browser"; it holds a login code.
bool is_studio_sign_in_link(std::string_view text);
bool opens_in_studio(std::string_view text);
std::string redact_launch_links(std::string_view text);

}
