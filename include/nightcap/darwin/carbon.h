// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string_view>

#include "nightcap/loader/host_library.h"

namespace nightcap::darwin {

inline constexpr std::string_view kCarbonInstallName = "/System/Library/Frameworks/Carbon.framework/Versions/A/Carbon";

// The keyboard half of Carbon: Text Input Sources and the low-memory keyboard
// globals. The keyboard is always a US ANSI one with English input.
loader::HostLibrary make_carbon();

// The x, y, width and height of an HIShape the Carbon theme calls made; false for anything else.
bool hi_shape_bounds(const void* shape, double bounds[4]);

inline constexpr std::string_view kApplicationServicesInstallName =
    "/System/Library/Frameworks/ApplicationServices.framework/Versions/A/ApplicationServices";

// The Pasteboard API. The clipboard's plain-text flavors are the host clipboard.
loader::HostLibrary make_applicationservices();

}  // namespace nightcap::darwin
