// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <initializer_list>
#include <vector>

#include "nightcap/platform/cursor.h"

namespace nightcap::window {

// The first of `names` the desktop's cursor theme has, for the cursors SDL has no name for. The picture for an
// unscaled screen comes first, then sharper ones for scaled screens. Empty when the theme has none of them.
std::vector<CursorImage> LoadThemeCursor(const CursorTheme& theme, std::initializer_list<const char*> names);

}
