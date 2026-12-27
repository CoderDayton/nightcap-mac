// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import org.kde.kirigami as Kirigami

Rectangle {
    id: chip

    property string text: ""
    property string tone: "plain"
    property bool dot: false
    readonly property color ink: chip.tone === "good" ? Kirigami.Theme.positiveTextColor
        : chip.tone === "warn" ? Kirigami.Theme.neutralTextColor
        : chip.tone === "accent" ? Style.accentInk : Kirigami.Theme.textColor

    implicitWidth: row.implicitWidth + Style.unit * 4
    implicitHeight: Style.px(22)
    radius: Style.radiusSmall
    color: Qt.alpha(chip.ink, chip.tone === "plain" ? 0.08 : 0.14)
    Accessible.role: Accessible.StaticText
    Accessible.name: chip.text

    Row {
        id: row

        anchors.centerIn: parent
        spacing: Style.unit * 1.5

        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            visible: chip.dot
            width: 7
            height: 7
            radius: 4
            color: chip.ink
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: chip.text
            font.pixelSize: Style.textSmall
            font.weight: Font.Medium
            color: chip.tone === "plain" ? Qt.alpha(chip.ink, 0.8) : chip.ink
        }
    }
}
