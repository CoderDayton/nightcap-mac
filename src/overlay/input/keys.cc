// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/overlay/input/keys.h"

#include <algorithm>
#include <atomic>
#include <bit>

namespace nightcap::overlay {
namespace {

constexpr Letters kUsual = {'W', 'A', 'S', 'D', 'Q', 'E', 'R', 'F'};

std::atomic<std::uint64_t> g_letters{std::bit_cast<std::uint64_t>(kUsual)};

}

std::optional<Key> KeyOf(std::uint32_t scancode) {
    if (const auto letter = std::ranges::find(kLetterScancodes, scancode); letter != kLetterScancodes.end()) {
        return static_cast<Key>(letter - kLetterScancodes.begin());
    }
    switch (scancode) {
    case 30: return Key::kOne;
    case 31: return Key::kTwo;
    case 32: return Key::kThree;
    case 33: return Key::kFour;
    case 43: return Key::kTab;
    case 44: return Key::kSpace;
    case 225:
    case 229: return Key::kShift;
    case 224:
    case 228: return Key::kCtrl;
    default: return std::nullopt;
    }
}

bool SetLetters(const Letters& letters) {
    Letters shown = letters;
    for (std::size_t i = 0; i < kLetterCount; ++i) {
        char& letter = shown[i];
        if (letter >= 'a' && letter <= 'z') letter = static_cast<char>(letter - 'a' + 'A');
        // A Cyrillic or Greek layout has no such letter, and games there still say WASD.
        if (letter <= ' ' || letter > '~') letter = kUsual[i];
    }
    const auto packed = std::bit_cast<std::uint64_t>(shown);
    return g_letters.exchange(packed, std::memory_order_relaxed) != packed;
}

Letters CurrentLetters() { return std::bit_cast<Letters>(g_letters.load(std::memory_order_relaxed)); }

}
