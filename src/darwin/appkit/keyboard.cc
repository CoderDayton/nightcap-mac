// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "keyboard.h"

#include <algorithm>
#include <array>

#include "ak.h"
#include "nightcap/darwin/appkit.h"
#include "nightcap/platform/mac_keys.h"
#include "nightcap/webview/panel_keys.h"

namespace nightcap::darwin {
namespace {

constexpr std::uint16_t kPrintableKeys = 51;

struct Layout {
    std::array<std::array<std::uint32_t, 4>, kPrintableKeys> keys{};
    bool latin = false;
};
std::optional<Layout> g_layout;

bool digit(std::uint32_t c) { return c >= '0' && c <= '9'; }

// What a dead key types when it is not left waiting for a letter, by its xkb symbol; 0 for the rare ones.
std::uint32_t accent(std::uint32_t dead) {
    constexpr std::uint32_t kGrave = 0xfe50;
    constexpr std::array<std::uint32_t, 13> kAccents{'`',  0xb4,  '^',   '~',   0xaf, 0x2d8, 0x2d9,
                                                     0xa8, 0x2da, 0x2dd, 0x2c7, 0xb8, 0x2db};
    return dead >= kGrave && dead - kGrave < kAccents.size() ? kAccents[dead - kGrave] : 0;
}

void add_accents(Layout& layout) {
    const auto dead_keys = appkit_backend().dead_keys();
    if (dead_keys.empty()) return;
    const auto types = [&](std::uint32_t c) {
        return std::ranges::any_of(layout.keys, [c](const auto& levels) { return levels[0] == c || levels[1] == c; });
    };
    // US International's quote key is dead and has no other key for its quotes, as on a Mac.
    const bool has_quote = types('\''), has_double_quote = types('"');
    for (std::uint16_t key = 0; key < kPrintableKeys; ++key) {
        const auto dead = dead_keys.find(webview::linux_key(key).value_or(0));
        if (dead == dead_keys.end()) continue;
        for (std::size_t level = 0; level < dead->second.size(); ++level) {
            std::uint32_t c = accent(dead->second[level]);
            if (c == 0xb4 && !has_quote) c = '\'';
            if (c == 0xa8 && !has_double_quote) c = '"';
            if (c != 0) layout.keys[key][level] = c;
        }
    }
}

const Layout& layout() {
    if (g_layout) return *g_layout;
    Layout& read = g_layout.emplace();
    for (std::uint16_t key = 0; key < kPrintableKeys; ++key) read.keys[key] = appkit_backend().key_characters(key);
    add_accents(read);
    for (std::array<std::uint32_t, 4>& levels : read.keys) {
        // Qt takes the plain character as the shortcut's, and AZERTY's digits need Shift. Its minus is Ctrl+-, though.
        if (digit(levels[1]) && !digit(levels[0]) && levels[0] != '-') levels[0] = levels[1];
    }
    const auto types = [&](std::uint32_t c) {
        return std::ranges::any_of(read.keys, [c](const auto& levels) { return levels[0] == c; });
    };
    read.latin = types('a') && types('z');
    return read;
}

}  // namespace

bool layout_is_latin() { return layout().latin; }

void forget_keyboard_layout() { g_layout.reset(); }

std::optional<char16_t> layout_character(std::uint16_t key, bool shift) {
    if (key >= kPrintableKeys || us_character(key, false) < u' ' || !layout_is_latin()) return std::nullopt;
    const std::array<std::uint32_t, 4>& levels = layout().keys[key];
    const std::size_t level = shift ? 1 : 0;
    // Qt never asks for AltGr's characters: the key reaches it without Option.
    const bool alt_gr = (ak::current_modifier_flags() & platform::kMacFlagRightOption) != 0;
    const std::uint32_t c = alt_gr && levels[level + 2] != 0 ? levels[level + 2] : levels[level];
    return c <= 0xffff ? static_cast<char16_t>(c) : u'\0';
}

}  // namespace nightcap::darwin
