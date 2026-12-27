// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

T.Button {
    id: segment

    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }

    property bool on: false
    property bool multi: false
    // Off when picking this side means "nothing on", so a chosen Off doesn't read as active.
    property bool accent: true
    property string groupName: ""

    implicitWidth: label.implicitWidth + Style.unit * 6
    implicitHeight: Style.control
    font.pixelSize: Style.textBody
    font.weight: segment.on ? Font.DemiBold : Font.Normal
    opacity: segment.enabled ? 1 : Style.dim
    Accessible.role: segment.multi ? Accessible.CheckBox : Accessible.RadioButton
    Accessible.name: segment.text
    Accessible.description: segment.groupName
    Accessible.checkable: true
    Accessible.checked: segment.on

    Keys.onReturnPressed: segment.clicked()
    Keys.onEnterPressed: segment.clicked()
    Keys.onLeftPressed: segment.nextItemInFocusChain(false).forceActiveFocus(Qt.BacktabFocusReason)
    Keys.onRightPressed: segment.nextItemInFocusChain(true).forceActiveFocus(Qt.TabFocusReason)

    contentItem: Text {
        id: label

        text: segment.text
        font: segment.font
        color: segment.on && segment.accent ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }

    background: Item {
        DropShadow {
            visible: segment.enabled
            pressed: segment.down
            radius: Style.radiusSmall
        }
        Rectangle {
            readonly property color surface: Qt.tint(Kirigami.Theme.backgroundColor,
                Qt.alpha(Kirigami.Theme.textColor, Style.fill))

            anchors.fill: parent
            radius: Style.radiusSmall
            color: Qt.alpha(segment.on && segment.accent ? Kirigami.Theme.highlightColor
                : Qt.tint(surface, Qt.alpha(Kirigami.Theme.textColor, segment.on || segment.down ? 0.24
                                            : segment.hovered ? Style.tint : 0.1)), Style.face)
            border.width: segment.visualFocus ? 2 : 0
            border.color: segment.on && segment.accent ? Kirigami.Theme.highlightedTextColor
                : Kirigami.Theme.highlightColor
        }
    }
}
