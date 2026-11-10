// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <string_view>

#include "nightcap/loader/host_library.h"

namespace nightcap::darwin {

inline constexpr std::string_view kCarbonInstallName = "/System/Library/Frameworks/Carbon.framework/Versions/A/Carbon";

// The keyboard half of Carbon: Text Input Sources and the low-memory keyboard
// globals. The keyboard is always a US ANSI one with English input.
loader::HostLibrary make_carbon();

}  // namespace nightcap::darwin
