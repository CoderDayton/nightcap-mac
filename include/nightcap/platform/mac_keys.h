// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_PLATFORM_MAC_KEYS_H_
#define NIGHTCAP_PLATFORM_MAC_KEYS_H_

#include <array>
#include <cstdint>
#include <set>
#include <string>

namespace nightcap::platform {

// What NSEvent reports for an SDL key: the client reads Mac virtual key codes
// (kVK_*) and NSEventModifierFlags.
inline constexpr std::uint32_t kNoMacKey = 0xff;
inline constexpr std::uint32_t kMacMenuKey = 110;
inline constexpr std::uint32_t kMacFlagCapsLock = 1u << 16, kMacFlagShift = 1u << 17, kMacFlagControl = 1u << 18,
                               kMacFlagOption = 1u << 19, kMacFlagCommand = 1u << 20;
// IOKit's NX_DEVICERALTKEYMASK, which NSEvent's flags carry next to Option.
inline constexpr std::uint32_t kMacFlagRightOption = 0x40;

std::uint32_t MacKeyCode(std::uint32_t sdl_scancode);
// Keys the Player gets as kNoMacKey.
bool IsStudioOnlyKey(std::uint32_t sdl_scancode);
std::uint32_t MacModifierFlags(std::uint32_t sdl_keymod);
bool IsModifierScancode(std::uint32_t sdl_scancode);
// UTF-8 for a printable key; empty for control keys and anything past the BMP.
std::string KeyText(std::uint32_t sdl_keycode);
// The SDL keycode a key types on the keyboard's own layout.
std::uint32_t LayoutKey(std::uint32_t sdl_scancode, std::uint32_t sdl_keymod);

// Roblox opens chat from the key where a US keyboard has "/". Where a layout has another character there, these are
// the held keys that type "/" instead, to send as that key.
class SlashKeys {
public:
    using Lookup = std::uint32_t (*)(std::uint32_t sdl_scancode, std::uint32_t sdl_keymod);
    explicit SlashKeys(Lookup lookup = &LayoutKey) : lookup_(lookup) {}

    // True when this press, repeat or release is the slash key's. A release follows its press, whatever Shift did since.
    bool Press(std::uint32_t sdl_scancode, std::uint32_t sdl_keymod, bool repeat, bool text_box_focused);
    bool Release(std::uint32_t sdl_scancode) { return held_.erase(sdl_scancode) != 0; }

private:
    Lookup lookup_;
    std::set<std::uint32_t> held_;
};

struct KeyCharacters {
    std::string text;
    std::string ignoring_modifiers;
};
KeyCharacters KeyCharactersFor(std::uint32_t sdl_scancode, std::uint32_t sdl_keymod, bool text_input_active = false);
// What a Mac key types alone, with Shift, with AltGr and with both; 0 for nothing.
std::array<std::uint32_t, 4> KeyLevelsOf(std::uint32_t mac_key);
// True when the key press should paste: Ctrl+V on the keyboard's own layout while a text box has focus.
bool PastesIntoTextBox(std::uint32_t sdl_scancode, std::uint32_t sdl_keymod, bool text_box_focused);

// Ctrl and Super trade places, so Ctrl+C arrives as Command+C; with Num Lock off the keypad moves the caret.
std::uint32_t LinuxShortcutKeymod(std::uint32_t sdl_keymod);
// The flags of a modifier key's own event in Studio, which knows a right-hand key by the exact value a Mac sends.
// Right Ctrl is the Mac's Control here, though it is Command in every other event.
std::uint32_t StudioModifierKeyFlags(std::uint32_t sdl_keymod);
// The same keys as every other event has them; other flags stay as they are.
std::uint32_t WithoutKeySides(std::uint32_t mac_flags);
std::uint32_t WithAltGrAsOption(std::uint32_t mac_flags);
std::uint32_t LinuxShortcutScancode(std::uint32_t sdl_scancode, std::uint32_t sdl_keymod);
// The character AppKit gives a key KeyText has none for (Return, Backspace, arrows, F-keys, the keypad); 0 for others.
std::uint32_t MacKeyCharacter(std::uint32_t sdl_scancode, std::uint32_t sdl_keymod);

}

#endif  // NIGHTCAP_PLATFORM_MAC_KEYS_H_
