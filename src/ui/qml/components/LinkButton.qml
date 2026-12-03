// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

T.Button {
    id: link

    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }

    property string detail: ""

    implicitWidth: label.implicitWidth + Style.unit * 2
    implicitHeight: label.implicitHeight + Style.unit
    font.pixelSize: Style.textSmall
    font.weight: Font.DemiBold
    opacity: link.enabled ? 1 : Style.dim
    Accessible.role: Accessible.Link
    Accessible.name: link.text
    Accessible.description: link.detail

    Keys.onReturnPressed: link.clicked()
    Keys.onEnterPressed: link.clicked()

    contentItem: Text {
        id: label

        text: link.text
        font.pixelSize: link.font.pixelSize
        font.weight: link.font.weight
        font.underline: link.hovered || link.visualFocus
        color: Style.accentInk
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }

    background: Rectangle {
        radius: Style.unit
        color: "transparent"
        border.width: link.visualFocus ? 1 : 0
        border.color: Kirigami.Theme.highlightColor
    }
}
