// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <format>
#include <iterator>
#include <set>
#include <string_view>

#include "nightcap/webview/panel_keys.h"

namespace nightcap::webview {
namespace {

// A key that types carries its US characters; any other carries its xkb symbol.
struct Key {
    std::uint8_t mac, linux;
    char plain, shifted;
    const char* symbol;
};

constexpr Key kKeys[] = {
    {0, 30, 'a', 'A', nullptr},
    {11, 48, 'b', 'B', nullptr},
    {8, 46, 'c', 'C', nullptr},
    {2, 32, 'd', 'D', nullptr},
    {14, 18, 'e', 'E', nullptr},
    {3, 33, 'f', 'F', nullptr},
    {5, 34, 'g', 'G', nullptr},
    {4, 35, 'h', 'H', nullptr},
    {34, 23, 'i', 'I', nullptr},
    {38, 36, 'j', 'J', nullptr},
    {40, 37, 'k', 'K', nullptr},
    {37, 38, 'l', 'L', nullptr},
    {46, 50, 'm', 'M', nullptr},
    {45, 49, 'n', 'N', nullptr},
    {31, 24, 'o', 'O', nullptr},
    {35, 25, 'p', 'P', nullptr},
    {12, 16, 'q', 'Q', nullptr},
    {15, 19, 'r', 'R', nullptr},
    {1, 31, 's', 'S', nullptr},
    {17, 20, 't', 'T', nullptr},
    {32, 22, 'u', 'U', nullptr},
    {9, 47, 'v', 'V', nullptr},
    {13, 17, 'w', 'W', nullptr},
    {7, 45, 'x', 'X', nullptr},
    {16, 21, 'y', 'Y', nullptr},
    {6, 44, 'z', 'Z', nullptr},
    {18, 2, '1', '!', nullptr},
    {19, 3, '2', '@', nullptr},
    {20, 4, '3', '#', nullptr},
    {21, 5, '4', '$', nullptr},
    {23, 6, '5', '%', nullptr},
    {22, 7, '6', '^', nullptr},
    {26, 8, '7', '&', nullptr},
    {28, 9, '8', '*', nullptr},
    {25, 10, '9', '(', nullptr},
    {29, 11, '0', ')', nullptr},
    {49, 57, ' ', ' ', nullptr},
    {27, 12, '-', '_', nullptr},
    {24, 13, '=', '+', nullptr},
    {33, 26, '[', '{', nullptr},
    {30, 27, ']', '}', nullptr},
    {42, 43, '\\', '|', nullptr},
    {41, 39, ';', ':', nullptr},
    {39, 40, '\'', '"', nullptr},
    {50, 41, '`', '~', nullptr},
    {43, 51, ',', '<', nullptr},
    {47, 52, '.', '>', nullptr},
    {44, 53, '/', '?', nullptr},
    {10, 86, '<', '>', nullptr},
    {36, 28, 0, 0, "Return"},
    {53, 1, 0, 0, "Escape"},
    {51, 14, 0, 0, "BackSpace"},
    {48, 15, 0, 0, "Tab"},
    {57, 58, 0, 0, "Caps_Lock"},
    {110, 127, 0, 0, "Menu"},
    {114, 110, 0, 0, "Insert"},
    {115, 102, 0, 0, "Home"},
    {116, 104, 0, 0, "Prior"},
    {117, 111, 0, 0, "Delete"},
    {119, 107, 0, 0, "End"},
    {121, 109, 0, 0, "Next"},
    {124, 106, 0, 0, "Right"},
    {123, 105, 0, 0, "Left"},
    {125, 108, 0, 0, "Down"},
    {126, 103, 0, 0, "Up"},
    {122, 59, 0, 0, "F1"},
    {120, 60, 0, 0, "F2"},
    {99, 61, 0, 0, "F3"},
    {118, 62, 0, 0, "F4"},
    {96, 63, 0, 0, "F5"},
    {97, 64, 0, 0, "F6"},
    {98, 65, 0, 0, "F7"},
    {100, 66, 0, 0, "F8"},
    {101, 67, 0, 0, "F9"},
    {109, 68, 0, 0, "F10"},
    {103, 87, 0, 0, "F11"},
    {111, 88, 0, 0, "F12"},
    {82, 82, 0, 0, "KP_0"},
    {83, 79, 0, 0, "KP_1"},
    {84, 80, 0, 0, "KP_2"},
    {85, 81, 0, 0, "KP_3"},
    {86, 75, 0, 0, "KP_4"},
    {87, 76, 0, 0, "KP_5"},
    {88, 77, 0, 0, "KP_6"},
    {89, 71, 0, 0, "KP_7"},
    {91, 72, 0, 0, "KP_8"},
    {92, 73, 0, 0, "KP_9"},
    {75, 98, 0, 0, "KP_Divide"},
    {67, 55, 0, 0, "KP_Multiply"},
    {78, 74, 0, 0, "KP_Subtract"},
    {69, 78, 0, 0, "KP_Add"},
    {76, 96, 0, 0, "KP_Enter"},
    {65, 83, 0, 0, "KP_Decimal"},
    {81, 117, 0, 0, "KP_Equal"},
    // Studio's Command is the keyboard's Ctrl.
    {55, 29, 0, 0, "Control_L"},
    {54, 97, 0, 0, "Control_R"},
    {56, 42, 0, 0, "Shift_L"},
    {60, 54, 0, 0, "Shift_R"},
    {58, 56, 0, 0, "Alt_L"},
    {61, 100, 0, 0, "ISO_Level3_Shift"},
    {59, 125, 0, 0, "Super_L"},
    {62, 126, 0, 0, "Super_R"},
};

struct Modifier {
    std::string_view name;
    std::array<std::uint8_t, 2> keys;
};
constexpr Modifier kModifiers[] = {{"Shift", {42, 54}}, {"Lock", {58}},       {"Control", {29, 97}},
                                   {"Mod1", {56}},      {"Mod4", {125, 126}}, {"Mod5", {100}}};

std::string symbol(std::uint32_t character) {
    if ((character & kDeadKey) != 0) return std::format("{:#x}", character & ~kDeadKey);
    return character >= 0x20 && character != 0x7f && character <= 0x10ffff ? std::format("U{:04X}", character)
                                                                           : std::string("NoSymbol");
}

// Caps Lock acts on a key whose two characters are one letter's cases.
bool letter(const KeyLevels& levels) {
    const std::uint32_t plain = levels[0], shifted = levels[1];
    if (plain >= 'a' && plain <= 'z') return shifted == plain - 0x20;
    const bool latin = plain >= 0xe0 && plain <= 0xfe && plain != 0xf7;
    const bool greek_or_cyrillic = plain >= 0x3b1 && plain <= 0x44f;
    return (latin || greek_or_cyrillic) && shifted == plain - 0x20;
}

constexpr std::string_view kTypes = R"(xkb_types {
type "ONE" { modifiers = none; level_name[Level1] = "Any"; };
type "KEY" { modifiers = Shift+Mod5; map[Shift] = Level2; map[Mod5] = Level3; map[Shift+Mod5] = Level4;
level_name[Level1] = "Base"; level_name[Level2] = "Shift"; level_name[Level3] = "Alt"; level_name[Level4] = "Both"; };
type "LETTER" { modifiers = Shift+Lock+Mod5; map[Shift] = Level2; map[Lock] = Level2; map[Shift+Lock] = Level1;
map[Mod5] = Level3; map[Shift+Mod5] = Level4; map[Lock+Mod5] = Level4; map[Shift+Lock+Mod5] = Level3;
level_name[Level1] = "Base"; level_name[Level2] = "Shift"; level_name[Level3] = "Alt"; level_name[Level4] = "Both"; };
};
xkb_compatibility { interpret.useModMapMods = AnyLevel; };
)";

}  // namespace

std::optional<std::uint32_t> linux_key(std::uint32_t mac_key) {
    const auto found = std::ranges::find(kKeys, mac_key, &Key::mac);
    if (found == std::end(kKeys)) return std::nullopt;
    return found->linux;
}

std::string panel_keymap(const KeyLayout& layout) {
    std::string codes = "xkb_keymap {\nxkb_keycodes { minimum = 8; maximum = 255;\n";
    std::string symbols = "xkb_symbols { name[Group1] = \"Desktop\";\n";
    std::set<std::uint8_t> composing;
    for (const Key& key : kKeys) {
        // An xkb key code is the Linux one plus 8.
        std::format_to(std::back_inserter(codes), "<K{}> = {};\n", key.linux, key.linux + 8);
        KeyLevels levels = layout ? layout(key.mac) : KeyLevels{};
        if (key.symbol != nullptr) {
            const bool composes = levels[0] == kComposeKey;
            if (composes) composing.insert(key.linux);
            std::format_to(std::back_inserter(symbols), "key <K{}> {{ type = \"ONE\", [ {} ] }};\n", key.linux,
                           composes ? "Multi_key" : key.symbol);
            continue;
        }
        if (levels[0] == 0 && levels[1] == 0)
            levels = {static_cast<std::uint32_t>(key.plain), static_cast<std::uint32_t>(key.shifted), 0, 0};
        std::format_to(std::back_inserter(symbols), "key <K{}> {{ type = \"{}\", [ {}, {}, {}, {} ] }};\n", key.linux,
                       letter(levels) ? "LETTER" : "KEY", symbol(levels[0]), symbol(levels[1]), symbol(levels[2]),
                       symbol(levels[3]));
    }
    for (const Modifier& modifier : kModifiers) {
        std::string keys;
        for (const std::uint8_t key : modifier.keys) {
            if (key != 0 && !composing.contains(key)) keys += std::format("{}<K{}>", keys.empty() ? "" : ", ", key);
        }
        if (!keys.empty())
            std::format_to(std::back_inserter(symbols), "modifier_map {} {{ {} }};\n", modifier.name, keys);
    }
    return codes + "};\n" + std::string(kTypes) + symbols + "};\n};\n";
}

}  // namespace nightcap::webview
