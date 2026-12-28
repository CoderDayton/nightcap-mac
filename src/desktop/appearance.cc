// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/desktop/appearance.h"

#include <charconv>

namespace nightcap::desktop {

std::optional<ColorScheme> ColorSchemeFromPortal(std::uint32_t value) {
    switch (value) {
    case 0: return ColorScheme::kNoPreference;
    case 1: return ColorScheme::kDark;
    case 2: return ColorScheme::kLight;
    default: return std::nullopt;
    }
}

std::optional<int> DoubleClickTimeFromText(std::string_view text) {
    int ms = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), ms);
    if (error != std::errc{} || end != text.data() + text.size() || ms <= 0) return std::nullopt;
    return ms;
}

}
