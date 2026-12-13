// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick

// The window's corners, see-through and glass. Only KWin blurs the desktop behind a window, so elsewhere its switch
// would do nothing and isn't shown.
SettingsCard {
    id: card

    hiddenKeys: card.backend.desktopBlur ? [] : ["launcher.blur_desktop"]
}
