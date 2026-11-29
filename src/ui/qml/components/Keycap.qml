// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import org.kde.kirigami as Kirigami

Rectangle {
    id: cap

    property string text: ""

    implicitWidth: Math.max(cap.implicitHeight, label.implicitWidth + Style.unit * 2.5)
    implicitHeight: Style.px(20)
    radius: 4
    color: Qt.alpha(Kirigami.Theme.textColor, Style.fill)
    border.width: 1
    border.color: Qt.alpha(Kirigami.Theme.textColor, Style.hairline)
    Accessible.ignored: true

    // The bottom edge reads as the key's side.
    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: 1
        height: 1
        color: Qt.alpha(Kirigami.Theme.textColor, Style.hairline)
    }
    Text {
        id: label

        anchors.centerIn: parent
        text: cap.text
        font.pixelSize: Style.px(11)
        font.weight: Font.Medium
        color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
    }
}
