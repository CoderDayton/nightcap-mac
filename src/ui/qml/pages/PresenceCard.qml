// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

SettingsCard {
    id: card

    readonly property PresencePreview preview: card.backend.presence

    lead: Rectangle {
        Layout.fillWidth: true
        Layout.topMargin: Style.unit * 2
        Layout.bottomMargin: Style.unit * 2
        implicitHeight: box.implicitHeight + Style.unit * 6
        radius: Style.radius
        color: Qt.alpha(Kirigami.Theme.textColor, Style.fill)
        border.width: 1
        border.color: Qt.alpha(Kirigami.Theme.textColor, 0.1)
        Accessible.role: Accessible.Grouping
        Accessible.name: qsTr("Preview of your Discord activity")
        Accessible.description: [card.preview.title, card.preview.details, card.preview.state].join(". ")

        RowLayout {
            id: box

            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.margins: Style.unit * 3
            spacing: Style.unit * 3

            Rectangle {
                Layout.alignment: Qt.AlignTop
                implicitWidth: 64
                implicitHeight: 64
                radius: Style.radius
                color: Qt.alpha(Kirigami.Theme.highlightColor, 0.22)

                Glyph {
                    anchors.centerIn: parent
                    name: "game"
                    size: 30
                    color: Kirigami.Theme.highlightColor
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2

                Words {
                    text: qsTr("PLAYING")
                    font.pixelSize: 10
                    font.weight: Font.Bold
                    font.letterSpacing: 0.6
                    opacity: Style.muted
                }
                Words {
                    Layout.fillWidth: true
                    visible: text !== ""
                    text: card.preview.title
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }
                Words {
                    Layout.fillWidth: true
                    visible: text !== ""
                    text: card.preview.details
                    font.pixelSize: Style.textSmall
                    elide: Text.ElideRight
                }
                Words {
                    Layout.fillWidth: true
                    visible: text !== ""
                    text: [card.preview.state, card.preview.elapsed].filter(part => part !== "").join(" · ")
                    font.pixelSize: Style.textSmall
                    opacity: Style.muted
                    elide: Text.ElideRight
                }
                Chip {
                    Layout.topMargin: Style.unit
                    visible: card.preview.button !== ""
                    text: card.preview.button
                    tone: "accent"
                }
            }
            Chip {
                Layout.alignment: Qt.AlignTop
                text: qsTr("Preview")
            }
        }
    }
}
