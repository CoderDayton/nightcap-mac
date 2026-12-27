// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// The soft shadow under a raised button: two offset layers, as the software renderer has no blur.
// Sits behind a nearly opaque face, which it follows down while pressed.
Item {
    id: shade

    property bool pressed: false
    property real radius: Style.radius

    anchors.fill: parent

    Rectangle {
        anchors.fill: parent
        anchors.topMargin: 3
        anchors.bottomMargin: shade.pressed ? -1 : -3
        radius: shade.radius + 1
        color: Qt.alpha("black", 0.18)
    }
    Rectangle {
        anchors.fill: parent
        anchors.topMargin: 1
        anchors.bottomMargin: shade.pressed ? 0 : -1
        radius: shade.radius
        color: Qt.alpha("black", 0.28)
    }
}
