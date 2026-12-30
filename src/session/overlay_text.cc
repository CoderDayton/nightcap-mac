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

overlay::KeysSettings KeysFrom(const config::OverlaySettings& settings) {
    using overlay::KeyPreset;
    using overlay::KeyStyle;
    using overlay::MouseParts;
    overlay::KeysSettings keys;
    keys.on = settings.keys;
    switch (settings.keys_style) {
    case config::KeysStyle::kKeycaps: keys.style = KeyStyle::kKeycaps; break;
    case config::KeysStyle::kOutline: keys.style = KeyStyle::kOutline; break;
    case config::KeysStyle::kPill: keys.style = KeyStyle::kPill; break;
    }
    switch (settings.keys_preset) {
    case config::KeysPreset::kMovement: keys.preset = KeyPreset::kMovement; break;
    case config::KeysPreset::kAction: keys.preset = KeyPreset::kAction; break;
    case config::KeysPreset::kFull: keys.preset = KeyPreset::kFull; break;
    }
    switch (settings.keys_mouse) {
    case config::KeysMouse::kOff: keys.mouse = MouseParts::kOff; break;
    case config::KeysMouse::kClicks: keys.mouse = MouseParts::kClicks; break;
    case config::KeysMouse::kMovement: keys.mouse = MouseParts::kMovement; break;
    }
    keys.above_stats = (settings.fps || settings.ping) && settings.position == config::OverlayPosition::kBottomLeft;
    return keys;
}

}
