// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Which app opens Roblox's join links (roblox-player: and roblox:), read and
// set in mimeapps.list the way `xdg-mime default` does.

#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/base/result.h"

namespace nightcap::desktop {

struct RobloxLinkDefaults {
  // Empty when no list names an app.
  std::string player;
  std::string deeplink;
};

// With `application_dirs`, apps that aren't installed in one of them are skipped.
RobloxLinkDefaults roblox_link_defaults(const std::vector<std::filesystem::path>& lookup,
                                        const std::vector<std::filesystem::path>& application_dirs = {});
// Puts `entry` first for both link types, keeping the apps already named after it.
Result<void> set_roblox_link_default(const std::filesystem::path& user_file, std::string_view entry);
Result<void> clear_roblox_link_default(const std::filesystem::path& user_file, std::string_view entry);
std::string desktop_entry_name(const std::vector<std::filesystem::path>& application_dirs, std::string_view entry);

}
