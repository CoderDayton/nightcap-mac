// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "coretext/font_library.h"
#include "foundation/fnd.h"
#include "nightcap/loader/host_library.h"

namespace nightcap::darwin::text {

// CGFont and CGDataProvider; both libraries make fonts, so either may come first.
void ensure_graphics_font_classes();
fnd::Id new_graphics_font(FaceRef face);
FaceRef face_of_graphics_font(fnd::Id font);
std::optional<std::span<const std::uint8_t>> provider_bytes(fnd::Id provider);

// CTFont's parts, for lines and glyph drawing in ct_line.cc.
struct FontParts {
    FaceRef face;
    double size;
    double matrix[6];
};
bool font_parts(fnd::Id font, FontParts& out);
fnd::Id new_font_with(const FontParts& parts);  // owned
fnd::Id new_default_font();                     // owned
void define_lines(loader::HostLibrary& library);
void define_graphics_fonts(loader::HostLibrary& library);

}  // namespace nightcap::darwin::text
