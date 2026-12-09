// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace nightcap::run {

// `json` (fflags.json merged) with the flags every desktop launch sets; a value
// `json` already has stays.
std::string AddLaunchFlags(std::string_view json);
// Those of them the client applies only through the client settings patch.
std::vector<std::string_view> LaunchFlagNames();

}
