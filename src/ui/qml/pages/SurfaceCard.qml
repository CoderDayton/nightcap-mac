// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick

// The window's title bar, corners, see-through and glass. Glass needs the desktop to blur behind the window, so on a
// desktop that can't, its switch would do nothing and isn't shown.
SettingsCard {
    id: card

    hiddenKeys: card.backend.desktopBlur ? [] : ["launcher.blur_desktop"]
    floors: ({"launcher.window_opacity": Style.opacityFloor})
}
