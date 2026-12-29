// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ak.h"

namespace nightcap::darwin::ak {

// The Mac title bar of Studio's settings. Studio draws a title bar of its own in its main window and leaves room in it
// for the buttons macOS has there. Main thread only.

bool mac_title_bar_wanted();
void add_title_buttons(Id window);
void remove_title_buttons(Id window);
// The window has another content view, or none.
void move_title_buttons(Id window);
// Close, minimize and zoom are 0, 1 and 2, as in NSWindowButton. Null for any other, without a Mac title bar, or
// with its buttons on the right.
Id title_button(Id window, std::int64_t which);
// Once a pump. `views_changed` says that views may have moved since the last one.
void follow_title_buttons(bool views_changed);

// Points are from the top left of the window's content. A press or release is true when a button took it.
void hover_title_buttons(Id window, double x, double y);
bool press_title_button(Id window, double x, double y);
bool release_title_button(double x, double y);
bool title_button_is_held();

}  // namespace nightcap::darwin::ak
