// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <string_view>

namespace nightcap::run {

// Apply launch defaults without replacing values from fflags.json.
std::string AddLaunchFlags(std::string_view json, bool high_dpi);

}
