// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_PLATFORM_MAC_KEYS_H_
#define NIGHTCAP_PLATFORM_MAC_KEYS_H_

#include <cstdint>
#include <string>

namespace nightcap::platform {

// What NSEvent reports for an SDL key: the client reads Mac virtual key codes
// (kVK_*) and NSEventModifierFlags.
inline constexpr std::uint32_t kNoMacKey = 0xff;
inline constexpr std::uint32_t kMacFlagCapsLock = 1u << 16, kMacFlagShift = 1u << 17, kMacFlagControl = 1u << 18,
                               kMacFlagOption = 1u << 19, kMacFlagCommand = 1u << 20;

std::uint32_t MacKeyCode(std::uint32_t sdl_scancode);
std::uint32_t MacModifierFlags(std::uint32_t sdl_keymod);
bool IsModifierScancode(std::uint32_t sdl_scancode);
// UTF-8 for a printable key; empty for control keys and anything past the BMP.
std::string KeyText(std::uint32_t sdl_keycode);

struct KeyCharacters {
  std::string text;
  std::string ignoring_modifiers;
};
KeyCharacters KeyCharactersFor(std::uint32_t sdl_scancode, std::uint32_t sdl_keymod, bool text_input_active = false);
// True when the key press should paste: Ctrl+V on the keyboard's own layout while a text box has focus.
bool PastesIntoTextBox(std::uint32_t sdl_scancode, std::uint32_t sdl_keymod, bool text_box_focused);
// The Mac mouse button Roblox's menus take as Back (a mouse's front thumb button).
inline constexpr int kMacBackButton = 4;
// True when a bare Escape press should also click kMacBackButton, as Android's Back did in Nightcap 0.x: Roblox's
// menus outside a game close on it, Escape alone doesn't.
bool EscapeGoesBack(std::uint32_t sdl_scancode, std::uint32_t sdl_keymod, bool repeat, bool in_game);

}

#endif  // NIGHTCAP_PLATFORM_MAC_KEYS_H_
