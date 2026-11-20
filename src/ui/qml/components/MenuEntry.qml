// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

PushButton {
    id: entry

    signal chosen

    Layout.fillWidth: true
    quiet: true
    Accessible.role: Accessible.MenuItem
    KeyNavigation.down: entry.nextItemInFocusChain(true)
    KeyNavigation.up: entry.nextItemInFocusChain(false)
    onClicked: entry.chosen()
}
