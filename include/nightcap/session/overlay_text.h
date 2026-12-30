// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

#include "nightcap/overlay/canvas.h"

namespace nightcap::session {

// All that the overlays' edit mode needs from outside src/overlay.
overlay::TextDrawer MakeTextDrawer(const std::filesystem::path& font_folder);
std::string KeyName(std::uint32_t scancode);

}
