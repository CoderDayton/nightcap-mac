// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace nightcap::run {

// `json` (fflags.json merged) with the client's update check answering that no
// update is available, so Play never stops at Roblox's "Update Required" prompt
// for a release Nightcap hasn't approved yet. A value `json` already sets stays.
std::string AddUpdatePromptFlags(std::string_view json);

// Every flag AddUpdatePromptFlags can set: the client must be told to accept each.
std::vector<std::string_view> UpdatePromptFlagNames();

}  // namespace nightcap::run
