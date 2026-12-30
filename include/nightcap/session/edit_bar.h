// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>

#include "nightcap/overlay/editor.h"

namespace nightcap::session {

// Draws edit mode's bar in the font of the other overlays.
overlay::EditBarPainter MakeEditBarPainter(const std::filesystem::path& font_folder);

}
