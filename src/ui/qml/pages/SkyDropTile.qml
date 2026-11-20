// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

ColumnLayout {
    id: tile

    property bool active: false
    signal clicked

    Layout.preferredWidth: Style.skyTile
    Layout.maximumWidth: Style.skyTile
    Layout.alignment: Qt.AlignTop
    spacing: Style.unit * 1.5

    T.AbstractButton {
        id: thumb

        readonly property color ink: tile.active || thumb.visualFocus ? Kirigami.Theme.highlightColor
            : Qt.alpha(Kirigami.Theme.textColor, thumb.hovered ? 0.6 : 0.35)

        Layout.fillWidth: true
        Layout.preferredHeight: Math.round(width * 0.62)
        opacity: thumb.enabled ? 1 : Style.dim
        Accessible.role: Accessible.Button
        Accessible.name: qsTr("Import skies")
        Accessible.description: qsTr("Drop a folder or a zip file here, or press to pick one")
        Keys.onReturnPressed: thumb.clicked()
        Keys.onEnterPressed: thumb.clicked()
        onClicked: tile.clicked()

        background: Rectangle {
            radius: Style.radiusSmall
            color: Qt.alpha(Kirigami.Theme.textColor, tile.active ? Style.tint : Style.fill)

            Canvas {
                id: dashes

                readonly property real line: tile.active || thumb.visualFocus ? 2 : 1
                readonly property color ink: thumb.ink

                anchors.fill: parent
                renderStrategy: Canvas.Cooperative
                onLineChanged: dashes.requestPaint()
                onInkChanged: dashes.requestPaint()
                onPaint: {
                    const context = dashes.getContext("2d")
                    const inset = dashes.line / 2
                    const r = Style.radiusSmall
                    const w = dashes.width - dashes.line
                    const h = dashes.height - dashes.line
                    context.reset()
                    context.lineWidth = dashes.line
                    context.strokeStyle = dashes.ink
                    context.setLineDash([4, 3])
                    context.beginPath()
                    context.roundedRect(inset, inset, w, h, r, r)
                    context.stroke()
                }
            }
        }

        contentItem: Item {
            Glyph {
                anchors.centerIn: parent
                name: "plus"
                size: 20
                color: thumb.ink
            }
        }
    }
    Words {
        Layout.fillWidth: true
        text: qsTr("Drop a folder or zip")
        font.pixelSize: Style.textSmall
        opacity: Style.muted
        wrapMode: Text.Wrap
        maximumLineCount: 2
        elide: Text.ElideRight
    }
}
