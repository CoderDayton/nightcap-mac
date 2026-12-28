// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/platform/mac_keys.h"

#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_scancode.h>

namespace nightcap::platform {
namespace {

// IOKit's NX_NONCOALSESCEDMASK, NX_DEVICERSHIFTKEYMASK and NX_DEVICERCTLKEYMASK.
constexpr std::uint32_t kKeyEvent = 0x100, kRightShift = 0x4, kRightControl = 0x2000;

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
    case SDL_SCANCODE_NONUSBACKSLASH: return 10;
    case SDL_SCANCODE_CAPSLOCK: return 57;
    case SDL_SCANCODE_APPLICATION: return kMacMenuKey;
    case SDL_SCANCODE_INSERT: return 114;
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

bool IsStudioOnlyKey(std::uint32_t sdl_scancode) {
    return sdl_scancode == SDL_SCANCODE_NONUSBACKSLASH || sdl_scancode == SDL_SCANCODE_INSERT ||
           sdl_scancode == SDL_SCANCODE_APPLICATION;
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

std::array<std::uint32_t, 4> KeyLevelsOf(std::uint32_t mac_key) {
    std::array<std::uint32_t, 4> levels{};
    if (mac_key == kNoMacKey) return levels;
    std::uint32_t scancode = 0;
    while (scancode < SDL_SCANCODE_COUNT && MacKeyCode(scancode) != mac_key) ++scancode;
    if (scancode == SDL_SCANCODE_COUNT) return levels;
    constexpr std::array<SDL_Keymod, 4> kHeld{
        SDL_KMOD_NONE, SDL_KMOD_SHIFT, SDL_KMOD_MODE, SDL_KMOD_MODE | SDL_KMOD_SHIFT};
    for (std::size_t i = 0; i < levels.size(); ++i) {
        const SDL_Keycode key = SDL_GetKeyFromScancode(static_cast<SDL_Scancode>(scancode), kHeld[i], false);
        const bool character = key >= SDLK_SPACE && key != SDLK_DELETE && key <= 0x10ffff;
        levels[i] = character ? key : 0;
    }
    // A layout without AltGr answers with the plain key.
    if (levels[2] == levels[0] && levels[3] == levels[1]) levels[2] = levels[3] = 0;
    return levels;
}

bool PastesIntoTextBox(std::uint32_t sdl_scancode, std::uint32_t sdl_keymod, bool text_box_focused) {
    const auto mod = static_cast<SDL_Keymod>(sdl_keymod);
    if (!text_box_focused || (mod & SDL_KMOD_CTRL) == 0 || (mod & (SDL_KMOD_ALT | SDL_KMOD_GUI)) != 0) return false;
    return SDL_GetKeyFromScancode(static_cast<SDL_Scancode>(sdl_scancode), SDL_KMOD_NONE, false) == SDLK_V;
}

std::uint32_t LinuxShortcutKeymod(std::uint32_t sdl_keymod) {
    std::uint32_t mod = sdl_keymod & ~static_cast<std::uint32_t>(SDL_KMOD_CTRL | SDL_KMOD_GUI);
    if ((sdl_keymod & SDL_KMOD_LCTRL) != 0) mod |= SDL_KMOD_LGUI;
    if ((sdl_keymod & SDL_KMOD_RCTRL) != 0) mod |= SDL_KMOD_RGUI;
    if ((sdl_keymod & SDL_KMOD_LGUI) != 0) mod |= SDL_KMOD_LCTRL;
    if ((sdl_keymod & SDL_KMOD_RGUI) != 0) mod |= SDL_KMOD_RCTRL;
    return mod;
}

std::uint32_t StudioModifierKeyFlags(std::uint32_t sdl_keymod) {
    std::uint32_t mod = LinuxShortcutKeymod(sdl_keymod);
    std::uint32_t sides = kKeyEvent;
    if ((sdl_keymod & SDL_KMOD_RCTRL) != 0) {
        mod = (mod & ~static_cast<std::uint32_t>(SDL_KMOD_RGUI)) | SDL_KMOD_RCTRL;
        sides |= kRightControl;
    }
    if ((sdl_keymod & SDL_KMOD_RSHIFT) != 0) sides |= kRightShift;
    if ((sdl_keymod & (SDL_KMOD_RALT | SDL_KMOD_MODE)) != 0) sides |= kMacFlagRightOption;
    return MacModifierFlags(mod) | sides;
}

std::uint32_t WithoutKeySides(std::uint32_t mac_flags) {
    if ((mac_flags & kKeyEvent) == 0) return mac_flags;
    std::uint32_t flags = mac_flags & ~(kKeyEvent | kRightShift | kRightControl);
    if ((mac_flags & kRightControl) != 0) flags = (flags & ~kMacFlagControl) | kMacFlagCommand;
    // Alone it is AltGr.
    if ((flags & kMacFlagOption) != 0) flags &= ~kMacFlagRightOption;
    return flags;
}

std::uint32_t WithAltGrAsOption(std::uint32_t mac_flags) {
    const bool alt_gr = (mac_flags & kKeyEvent) != 0 && (mac_flags & kMacFlagRightOption) != 0;
    return alt_gr ? mac_flags | kMacFlagOption : mac_flags;
}

std::uint32_t LinuxShortcutScancode(std::uint32_t sdl_scancode, std::uint32_t sdl_keymod) {
    switch (sdl_scancode) {
    case SDL_SCANCODE_LCTRL: return SDL_SCANCODE_LGUI;
    case SDL_SCANCODE_RCTRL: return SDL_SCANCODE_RGUI;
    case SDL_SCANCODE_LGUI: return SDL_SCANCODE_LCTRL;
    case SDL_SCANCODE_RGUI: return SDL_SCANCODE_RCTRL;
    default: break;
    }
    if ((sdl_keymod & SDL_KMOD_NUM) != 0) return sdl_scancode;
    switch (sdl_scancode) {
    case SDL_SCANCODE_KP_0: return SDL_SCANCODE_INSERT;
    case SDL_SCANCODE_KP_1: return SDL_SCANCODE_END;
    case SDL_SCANCODE_KP_2: return SDL_SCANCODE_DOWN;
    case SDL_SCANCODE_KP_3: return SDL_SCANCODE_PAGEDOWN;
    case SDL_SCANCODE_KP_4: return SDL_SCANCODE_LEFT;
    case SDL_SCANCODE_KP_6: return SDL_SCANCODE_RIGHT;
    case SDL_SCANCODE_KP_7: return SDL_SCANCODE_HOME;
    case SDL_SCANCODE_KP_8: return SDL_SCANCODE_UP;
    case SDL_SCANCODE_KP_9: return SDL_SCANCODE_PAGEUP;
    case SDL_SCANCODE_KP_PERIOD: return SDL_SCANCODE_DELETE;
    default: return sdl_scancode;
    }
}

// NSEvent.h's function-key code points, and the ASCII controls Mac keyboards send.
std::uint32_t MacKeyCharacter(std::uint32_t sdl_scancode, std::uint32_t sdl_keymod) {
    if (sdl_scancode >= SDL_SCANCODE_F1 && sdl_scancode <= SDL_SCANCODE_F12)
        return 0xf704 + (sdl_scancode - SDL_SCANCODE_F1);
    if (sdl_scancode >= SDL_SCANCODE_KP_1 && sdl_scancode <= SDL_SCANCODE_KP_9)
        return '1' + (sdl_scancode - SDL_SCANCODE_KP_1);
    switch (sdl_scancode) {
    case SDL_SCANCODE_RETURN: return 0x0d;
    case SDL_SCANCODE_KP_ENTER: return 0x03;
    case SDL_SCANCODE_BACKSPACE: return 0x7f;
    case SDL_SCANCODE_TAB: return (sdl_keymod & SDL_KMOD_SHIFT) != 0 ? 0x19 : 0x09;
    case SDL_SCANCODE_ESCAPE: return 0x1b;
    case SDL_SCANCODE_UP: return 0xf700;
    case SDL_SCANCODE_DOWN: return 0xf701;
    case SDL_SCANCODE_LEFT: return 0xf702;
    case SDL_SCANCODE_RIGHT: return 0xf703;
    case SDL_SCANCODE_APPLICATION:
        // A layout can make it Compose.
        return SDL_GetKeyFromScancode(SDL_SCANCODE_APPLICATION, SDL_KMOD_NONE, false) == SDLK_APPLICATION ? 0xf735 : 0;
    case SDL_SCANCODE_INSERT: return 0xf727;
    case SDL_SCANCODE_DELETE: return 0xf728;
    case SDL_SCANCODE_HOME: return 0xf729;
    case SDL_SCANCODE_END: return 0xf72b;
    case SDL_SCANCODE_PAGEUP: return 0xf72c;
    case SDL_SCANCODE_PAGEDOWN: return 0xf72d;
    case SDL_SCANCODE_KP_0: return '0';
    case SDL_SCANCODE_KP_PERIOD: return '.';
    case SDL_SCANCODE_KP_DIVIDE: return '/';
    case SDL_SCANCODE_KP_MULTIPLY: return '*';
    case SDL_SCANCODE_KP_MINUS: return '-';
    case SDL_SCANCODE_KP_PLUS: return '+';
    case SDL_SCANCODE_KP_EQUALS: return '=';
    default: return 0;
    }
}

}  // namespace nightcap::platform
