// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <string_view>
#include <vector>

#include "nightcap/base/result.h"

namespace nightcap::desktop {

// Join links only: another Studio may rely on its own sign-in links.
// Never replaces another app's default: a link type is taken only when no
// `lookup` file (mimeapps.list, in the spec's order) has one. True when it took any.
Result<bool> take_roblox_links(const std::vector<std::filesystem::path>& lookup, const std::filesystem::path& user_file,
                               std::string_view entry);

// Takes `entry` back out of `user_file`, leaving other apps' defaults alone.
Result<void> release_roblox_links(const std::filesystem::path& user_file, std::string_view entry);

}
