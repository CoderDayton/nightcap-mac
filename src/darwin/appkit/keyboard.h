// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

namespace nightcap::darwin {

// Leads the layout blob Carbon hands out; UCKeyTranslate accepts only it.
inline constexpr char kKeyboardLayoutMagic[] = "NCUCHR01";
inline constexpr std::size_t kKeyboardLayoutMagicSize = sizeof kKeyboardLayoutMagic - 1;

// The character a shortcut knows a Mac key by in the desktop's layout, 0 for none. Nothing where the US one stands:
// keys that type no character, and layouts without Latin letters, which a Mac also leaves while Command is held.
std::optional<char16_t> layout_character(std::uint16_t key, bool shift);
bool layout_is_latin();
void forget_keyboard_layout();

// A Mac key's character on a US keyboard, 0 for none.
char16_t us_character(std::uint16_t key, bool shift);

}  // namespace nightcap::darwin
