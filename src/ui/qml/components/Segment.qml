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
        color: segment.on && segment.accent ? Style.accentInk : Kirigami.Theme.textColor
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }

    background: Rectangle {
        radius: Style.radiusSmall
        color: segment.on && segment.accent ? Qt.alpha(Kirigami.Theme.highlightColor, Style.tint)
            : Qt.alpha(Kirigami.Theme.textColor, segment.on || segment.down ? Style.tint
                                                 : segment.hovered ? Style.hover : Style.fill)
        border.width: segment.visualFocus ? 2 : 1
        border.color: (segment.on && segment.accent) || segment.visualFocus ? Kirigami.Theme.highlightColor
            : Qt.alpha(Kirigami.Theme.textColor, segment.on ? Style.hairline * 2 : Style.hairline)

        Behavior on color {
            ColorAnimation {
                duration: Style.fast
            }
        }
        Behavior on border.color {
            ColorAnimation {
                duration: Style.fast
            }
        }
    }
}
