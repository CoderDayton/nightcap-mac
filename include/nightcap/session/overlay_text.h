// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

#include "nightcap/config/settings.h"
#include "nightcap/overlay/canvas.h"
#include "nightcap/overlay/input/keys_overlay.h"

namespace nightcap::session {

// All that edit mode and the keys overlay need from outside src/overlay.
overlay::TextDrawer MakeTextDrawer(const std::filesystem::path& font_folder);
std::string KeyName(std::uint32_t scancode);
overlay::KeysSettings KeysFrom(const config::OverlaySettings& settings);

}
