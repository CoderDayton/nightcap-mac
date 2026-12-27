// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "keyboard.h"

#include <algorithm>
#include <array>

#include "ak.h"
#include "nightcap/darwin/appkit.h"
#include "nightcap/platform/mac_keys.h"

namespace nightcap::darwin {
namespace {

constexpr std::uint16_t kPrintableKeys = 51;

struct Layout {
    std::array<std::array<std::uint32_t, 4>, kPrintableKeys> keys{};
    bool latin = false;
};
std::optional<Layout> g_layout;

bool digit(std::uint32_t c) { return c >= '0' && c <= '9'; }

const Layout& layout() {
    if (g_layout) return *g_layout;
    Layout& read = g_layout.emplace();
    for (std::uint16_t key = 0; key < kPrintableKeys; ++key) {
        std::array<std::uint32_t, 4>& levels = read.keys[key];
        levels = appkit_backend().key_characters(key);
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
