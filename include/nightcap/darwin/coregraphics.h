// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string_view>

#include "nightcap/loader/host_library.h"

namespace nightcap::darwin {

inline constexpr std::string_view kCoreGraphicsInstallName =
    "/System/Library/Frameworks/CoreGraphics.framework/Versions/A/CoreGraphics";

// One 1920x1080 display whose physical size follows the host's displays at 96 dpi, rectangle helpers
// and input events that are kept but never delivered.
loader::HostLibrary make_coregraphics();
loader::HostLibrary make_colorsync();

// Studio's: CoreGraphics lists the host's displays, and Mac screen space starts at the main display's top-left.
// Off, as for the Player, it is the one display, at SDL's desktop coordinates.
void use_host_displays(bool on);
bool host_displays();

// False while the client holds the pointer with
// CGAssociateMouseAndMouseCursorPosition(false), its mouse lock.
bool mouse_associated();
bool mouse_lock_centered();
std::uint64_t mouse_place_warps();

}
