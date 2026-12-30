// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace nightcap::instance {

inline constexpr std::size_t kMaximumLaunchLinkBytes = 64 * 1024;

bool is_roblox_launch_link(std::string_view text);
// An absolute path to a file type Roblox Studio opens, .rbxl or .rbxlx.
bool is_roblox_place_path(std::string_view text);
// The browser's answer to Studio's "Login via Browser"; it holds a login code.
bool is_studio_sign_in_link(std::string_view text);
// Names one sign-in: the same for the page Studio opens and for the browser's answer, and for no other sign-in. Made
// from the OAuth `state` both carry, of which it gives nothing away. Empty when `url` has none.
std::string studio_sign_in_key(std::string_view url);
struct StudioPlace {
    std::int64_t place_id = 0;
    std::int64_t universe_id = 0;
};
// roblox.com's Edit button.
bool is_studio_edit_link(std::string_view text);
std::optional<StudioPlace> studio_edit_place(std::string_view link);
// Without the sign in ticket.
std::string studio_edit_link(const StudioPlace& place);
bool opens_in_studio(std::string_view text);
std::string redact_launch_links(std::string_view text);

}
