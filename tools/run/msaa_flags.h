// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace nightcap::run {

// `json` (fflags.json merged) with MSAA off (one sample); left to itself the client picks up to 4x.
// A value `json` already sets stays.
std::string AddMsaaFlags(std::string_view json);

// Every flag AddMsaaFlags can set: the client must be told to accept each.
std::vector<std::string_view> MsaaFlagNames();

}
