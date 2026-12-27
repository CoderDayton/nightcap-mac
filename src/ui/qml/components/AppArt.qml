// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// An app's drawing.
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
        source: "../art/switch-" + art.side + ".png"
        // Far larger than shown, so it shrinks through mipmaps to stay clean.
        mipmap: true
        Accessible.ignored: true
    }
}
