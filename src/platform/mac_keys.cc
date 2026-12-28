// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/platform/mac_keys.h"

#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_scancode.h>

namespace nightcap::platform {
namespace {

constexpr std::uint8_t kLetters[26] = {0,  11, 8,  2,  14, 3, 5,  4,  34, 38, 40, 37, 46,
                                       45, 31, 35, 12, 15, 1, 17, 32, 9,  13, 7,  16, 6};
constexpr std::uint8_t kDigits[10] = {18, 19, 20, 21, 23, 22, 26, 28, 25, 29};
constexpr std::uint8_t kFunction[12] = {122, 120, 99, 118, 96, 97, 98, 100, 101, 109, 103, 111};
constexpr std::uint8_t kKeypadDigits[10] = {82, 83, 84, 85, 86, 87, 88, 89, 91, 92};

}  // namespace

bool IsModifierScancode(std::uint32_t sdl_scancode) {
    return sdl_scancode >= SDL_SCANCODE_LCTRL && sdl_scancode <= SDL_SCANCODE_RGUI;
}

std::uint32_t MacModifierFlags(std::uint32_t sdl_keymod) {
    std::uint32_t flags = 0;
    if ((sdl_keymod & SDL_KMOD_SHIFT) != 0) flags |= kMacFlagShift;
    if ((sdl_keymod & SDL_KMOD_CTRL) != 0) flags |= kMacFlagControl;
    if ((sdl_keymod & SDL_KMOD_ALT) != 0) flags |= kMacFlagOption;
    if ((sdl_keymod & SDL_KMOD_GUI) != 0) flags |= kMacFlagCommand;
    if ((sdl_keymod & SDL_KMOD_CAPS) != 0) flags |= kMacFlagCapsLock;
    return flags;
}

std::uint32_t LayoutKey(std::uint32_t sdl_scancode, std::uint32_t sdl_keymod) {
    return SDL_GetKeyFromScancode(static_cast<SDL_Scancode>(sdl_scancode), static_cast<SDL_Keymod>(sdl_keymod), false);
}

bool SlashKeys::Press(std::uint32_t sdl_scancode, std::uint32_t sdl_keymod, bool repeat, bool text_box_focused) {
    if (repeat) return held_.contains(sdl_scancode);
    held_.erase(sdl_scancode);
    if (text_box_focused || (sdl_keymod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) != 0) return false;
    if (sdl_scancode != SDL_SCANCODE_KP_DIVIDE && lookup_(sdl_scancode, sdl_keymod) != SDLK_SLASH) return false;
    if (lookup_(SDL_SCANCODE_SLASH, SDL_KMOD_NONE) == SDLK_SLASH) return false;
    held_.insert(sdl_scancode);
    return true;
}

std::uint32_t MacKeyCode(std::uint32_t sdl_scancode) {
    const auto code = static_cast<SDL_Scancode>(sdl_scancode);
    if (code >= SDL_SCANCODE_A && code <= SDL_SCANCODE_Z) return kLetters[code - SDL_SCANCODE_A];
    if (code >= SDL_SCANCODE_1 && code <= SDL_SCANCODE_9) return kDigits[code - SDL_SCANCODE_1];
    if (code == SDL_SCANCODE_0) return kDigits[9];
    if (code >= SDL_SCANCODE_F1 && code <= SDL_SCANCODE_F12) return kFunction[code - SDL_SCANCODE_F1];
    if (code >= SDL_SCANCODE_KP_1 && code <= SDL_SCANCODE_KP_9) return kKeypadDigits[code - SDL_SCANCODE_KP_1 + 1];
    switch (code) {
    case SDL_SCANCODE_KP_0: return kKeypadDigits[0];
    case SDL_SCANCODE_RETURN: return 36;
    case SDL_SCANCODE_ESCAPE: return 53;
    case SDL_SCANCODE_BACKSPACE: return 51;
    case SDL_SCANCODE_TAB: return 48;
    case SDL_SCANCODE_SPACE: return 49;
    case SDL_SCANCODE_MINUS: return 27;
    case SDL_SCANCODE_EQUALS: return 24;
    case SDL_SCANCODE_LEFTBRACKET: return 33;
    case SDL_SCANCODE_RIGHTBRACKET: return 30;
    case SDL_SCANCODE_BACKSLASH: return 42;
    case SDL_SCANCODE_SEMICOLON: return 41;
    case SDL_SCANCODE_APOSTROPHE: return 39;
    case SDL_SCANCODE_GRAVE: return 50;
    case SDL_SCANCODE_COMMA: return 43;
    case SDL_SCANCODE_PERIOD: return 47;
    case SDL_SCANCODE_SLASH: return 44;
    case SDL_SCANCODE_CAPSLOCK: return 57;
    case SDL_SCANCODE_HOME: return 115;
    case SDL_SCANCODE_PAGEUP: return 116;
    case SDL_SCANCODE_DELETE: return 117;
    case SDL_SCANCODE_END: return 119;
    case SDL_SCANCODE_PAGEDOWN: return 121;
    case SDL_SCANCODE_RIGHT: return 124;
    case SDL_SCANCODE_LEFT: return 123;
    case SDL_SCANCODE_DOWN: return 125;
    case SDL_SCANCODE_UP: return 126;
    case SDL_SCANCODE_KP_DIVIDE: return 75;
    case SDL_SCANCODE_KP_MULTIPLY: return 67;
    case SDL_SCANCODE_KP_MINUS: return 78;
    case SDL_SCANCODE_KP_PLUS: return 69;
    case SDL_SCANCODE_KP_ENTER: return 76;
    case SDL_SCANCODE_KP_PERIOD: return 65;
    case SDL_SCANCODE_KP_EQUALS: return 81;
    case SDL_SCANCODE_LCTRL: return 59;
    case SDL_SCANCODE_RCTRL: return 62;
    case SDL_SCANCODE_LSHIFT: return 56;
    case SDL_SCANCODE_RSHIFT: return 60;
    case SDL_SCANCODE_LALT: return 58;
    case SDL_SCANCODE_RALT: return 61;
    case SDL_SCANCODE_LGUI: return 55;
    case SDL_SCANCODE_RGUI: return 54;
    default: return kNoMacKey;
    }
}

std::string KeyText(std::uint32_t key) {
    std::string out;
    if (key < 0x20 || key == 0x7f) return out;
    if (key < 0x80) {
        out.push_back(static_cast<char>(key));
    } else if (key < 0x800) {
        out.push_back(static_cast<char>(0xc0 | key >> 6));
        out.push_back(static_cast<char>(0x80 | (key & 0x3f)));
    } else if (key < 0x10000) {
        out.push_back(static_cast<char>(0xe0 | key >> 12));
        out.push_back(static_cast<char>(0x80 | (key >> 6 & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (key & 0x3f)));
    }
    return out;
}

KeyCharacters KeyCharactersFor(std::uint32_t sdl_scancode, std::uint32_t sdl_keymod, bool text_input_active) {
    const auto scancode = static_cast<SDL_Scancode>(sdl_scancode);
    const auto mod = static_cast<SDL_Keymod>(sdl_keymod);
    const auto shift_only = static_cast<SDL_Keymod>(mod & SDL_KMOD_SHIFT);
    KeyCharacters out{
        KeyText(SDL_GetKeyFromScancode(scancode, mod, false)),
        KeyText(SDL_GetKeyFromScancode(scancode, shift_only, false))};
    // SDL names the keypad divide key instead of the character it types, as a Mac keyboard reports it.
    if (scancode == SDL_SCANCODE_KP_DIVIDE) out = {"/", "/"};
    // Roblox drops a lone "/" from the text view and types it from the key press instead.
    if (text_input_active && (mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) == 0 && out.text != "/") out.text.clear();
    return out;
}

bool PastesIntoTextBox(std::uint32_t sdl_scancode, std::uint32_t sdl_keymod, bool text_box_focused) {
    const auto mod = static_cast<SDL_Keymod>(sdl_keymod);
    if (!text_box_focused || (mod & SDL_KMOD_CTRL) == 0 || (mod & (SDL_KMOD_ALT | SDL_KMOD_GUI)) != 0) return false;
    return SDL_GetKeyFromScancode(static_cast<SDL_Scancode>(sdl_scancode), SDL_KMOD_NONE, false) == SDLK_V;
}

}  // namespace nightcap::platform
