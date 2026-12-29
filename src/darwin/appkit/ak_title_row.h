// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ak.h"

namespace nightcap::darwin::ak {

// The Mac title bar of Studio's settings: a window with a Qt menu bar has no frame, and its menu bar holds the close,
// minimize and zoom buttons. Does nothing unless appkit::use_mac_title_bar() was called, or in an app without Qt.
void watch_for_menu_bars();
// Whether this point, from the top left of a window's content, is an empty part of its menu bar. Main thread only.
bool on_title_row(Id window, double x, double y);

}  // namespace nightcap::darwin::ak
