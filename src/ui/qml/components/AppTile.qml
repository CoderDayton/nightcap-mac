// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import org.kde.kirigami as Kirigami

// An app's drawing as a tile, tipped like the logo's, with a soft shadow and a light rim.
Item {
    id: tile

    // "player" or "studio".
    required property string side
    property real size: Style.px(44)

    implicitWidth: tile.size
    implicitHeight: tile.size

    Item {
        id: face

        // The drawings round their corners by 22 of their 96 units.
        readonly property real corner: face.width * 22 / 96

        anchors.fill: parent
        rotation: -8

        Kirigami.ShadowedRectangle {
            anchors.fill: parent
            radius: face.corner
            color: "#171040"
            shadow.size: tile.size * 0.32
            shadow.yOffset: tile.size * 0.09
            shadow.color: Qt.rgba(0, 0, 0, 0.6)
        }
        Image {
            objectName: "art"
            anchors.fill: parent
            source: "../art/switch-" + tile.side + ".svg"
            // Twice the size, so the tilted edges stay clean.
            sourceSize: Qt.size(tile.size * 2, tile.size * 2)
            smooth: true
            Accessible.ignored: true
        }
        Rectangle {
            anchors.fill: parent
            radius: face.corner
            color: "transparent"
            border.width: 1
            border.color: Qt.rgba(1, 1, 1, 0.18)
        }
    }
}
