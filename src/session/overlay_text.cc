// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/overlay_text.h"

#include <memory>

#include "hud_raster.h"
#include "nightcap/config/bindable_keys.h"
#include "nightcap/overlay/editor.h"

namespace nightcap::session {

static_assert(overlay::kMouseKeys == config::kMouseKeys);

overlay::TextDrawer MakeTextDrawer(const std::filesystem::path& font_folder) {
    return [raster = std::make_shared<hud::Raster>(font_folder)](const std::string& text, float size) {
        return raster->Text(text, size);
    };
}

std::string KeyName(std::uint32_t scancode) {
    const config::BindableKey* key = config::FindKeyByCode(static_cast<int>(scancode));
    return key != nullptr ? std::string(key->label) : std::string();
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
    switch (settings.keys_device) {
    case config::KeysDevice::kAuto: keys.device = overlay::Device::kAuto; break;
    case config::KeysDevice::kKeys: keys.device = overlay::Device::kKeys; break;
    case config::KeysDevice::kController: keys.device = overlay::Device::kController; break;
    }
    switch (settings.keys_controller) {
    case config::KeysController::kAuto: break;
    case config::KeysController::kXbox: keys.controller = overlay::PadKind::kXbox; break;
    case config::KeysController::kPlayStation: keys.controller = overlay::PadKind::kPlayStation; break;
    }
    return keys;
}

}
