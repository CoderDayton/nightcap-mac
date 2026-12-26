// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace nightcap::webview {

std::optional<std::uint32_t> linux_key(std::uint32_t mac_key);

// Bits in the order xkb numbers its real modifiers.
inline constexpr std::uint32_t kPanelShift = 1u << 0, kPanelLock = 1u << 1, kPanelControl = 1u << 2,
                               kPanelAlt = 1u << 3, kPanelSuper = 1u << 6, kPanelAltGr = 1u << 7;

// What a key types alone, with Shift, with AltGr and with both, as Unicode code points; 0 for nothing.
using KeyLevels = std::array<std::uint32_t, 4>;
// Set on a level that is a dead key; the rest of it is then an xkb symbol, not a character.
inline constexpr std::uint32_t kDeadKey = 1U << 31;
// The Compose key, which people put on keys that otherwise type nothing, such as Right Alt.
inline constexpr std::uint32_t kComposeKey = kDeadKey | 0xff20;
using KeyLayout = std::function<KeyLevels(std::uint32_t mac_key)>;

std::string panel_keymap(const KeyLayout& layout);

}  // namespace nightcap::webview
