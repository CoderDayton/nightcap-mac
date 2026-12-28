// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

namespace nightcap::darwin::ak {

// Has each Qt widget take its colors from its style again, and Studio's engine views draw again, once the running event
// is over. Setting the app's style sheet makes Studio's style library put back the palettes it saved under the theme
// before, and the engine views get the new color without a redraw. Does nothing in an app without Qt. Main thread only.
void refresh_qt_widget_colors();

// Gives every right-click menu the look of Roblox's File menu from now on, except one with a style sheet of its own.
// Studio's style library sizes a short menu too narrow for its text. Submenus also open sooner than Qt's 256 ms. Does
// nothing in an app without Qt.
void style_qt_menus();
// Whether a menu that style_qt_menus() covers is open. Main thread only.
bool qt_menu_is_open();
// Opens the right-click menu of the widget with focus, as Qt does for the Menu key everywhere but on a Mac. Main thread
// only.
void open_qt_context_menu();
// The title bar color of Studio's theme, which says whether menus are dark or light. Main thread only.
void set_qt_theme_color(std::uint32_t rgb);

}  // namespace nightcap::darwin::ak
