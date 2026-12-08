// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/desktop/appearance.h"

namespace nightcap::desktop {

std::optional<ColorScheme> ColorSchemeFromPortal(std::uint32_t value) {
    switch (value) {
    case 0: return ColorScheme::kNoPreference;
    case 1: return ColorScheme::kDark;
    case 2: return ColorScheme::kLight;
    default: return std::nullopt;
    }
}

}
