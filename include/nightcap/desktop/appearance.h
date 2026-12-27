// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <optional>

#include "nightcap/platform/cursor.h"

namespace nightcap::desktop {

enum class ColorScheme : std::uint8_t { kNoPreference, kDark, kLight };

std::optional<ColorScheme> ColorSchemeFromPortal(std::uint32_t value);

std::optional<ColorScheme> ReadDesktopColorScheme();

CursorTheme ReadDesktopCursorTheme();

}
