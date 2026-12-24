// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace nightcap::darwin::ak {

// Has each Qt widget take its colors from its style again if the app's palette changed since the last call. Setting the
// app's style sheet makes Studio's style library put back the palettes it saved under the theme before. Does nothing in
// an app without Qt. Main thread only.
void refresh_qt_widget_colors();

}  // namespace nightcap::darwin::ak
