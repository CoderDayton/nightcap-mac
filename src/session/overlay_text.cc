// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/overlay_text.h"

#include <SDL3/SDL.h>

#include <memory>

#include "hud_raster.h"

namespace nightcap::session {

overlay::TextDrawer MakeTextDrawer(const std::filesystem::path& font_folder) {
    return [raster = std::make_shared<hud::Raster>(font_folder)](const std::string& text, float size) {
        return raster->Text(text, size);
    };
}

std::string KeyName(std::uint32_t scancode) {
    if (scancode == SDL_SCANCODE_PAGEUP) return "Page Up";
    if (scancode == SDL_SCANCODE_PAGEDOWN) return "Page Down";
    return SDL_GetScancodeName(static_cast<SDL_Scancode>(scancode));
}

}
