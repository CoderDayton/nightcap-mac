// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "coretext/font_library.h"
#include "foundation/fnd.h"
#include "nightcap/loader/host_library.h"

namespace nightcap::darwin::text {

// CGFont and CGDataProvider; both libraries make fonts, so either may come first.
void ensure_graphics_font_classes();
fnd::Id new_graphics_font(FaceRef face);
FaceRef face_of_graphics_font(fnd::Id font);
void define_graphics_fonts(loader::HostLibrary& library);

}  // namespace nightcap::darwin::text
