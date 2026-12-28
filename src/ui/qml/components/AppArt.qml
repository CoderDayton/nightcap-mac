// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// An app's own logo, whichever icon was picked for it.
Item {
    id: art

    // "player" or "studio".
    required property string side
    property real size: Style.px(44)
    readonly property alias status: drawing.status
    readonly property alias source: drawing.source

    implicitWidth: art.size
    implicitHeight: art.size

    Image {
        id: drawing

        anchors.fill: parent
        source: art.side === "studio" ? "../app_icons/selected.svg" : "../logo.svg"
        // Twice the size shown, so the slanted edges stay clean.
        sourceSize: Qt.size(art.size * 2, art.size * 2)
        Accessible.ignored: true
    }
}
