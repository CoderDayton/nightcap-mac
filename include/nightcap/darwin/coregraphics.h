// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <string_view>

#include "nightcap/loader/host_library.h"

namespace nightcap::darwin {

inline constexpr std::string_view kCoreGraphicsInstallName =
    "/System/Library/Frameworks/CoreGraphics.framework/Versions/A/CoreGraphics";

// One 1920x1080 display, rectangle helpers and input events that are kept but never delivered.
loader::HostLibrary make_coregraphics();

}
