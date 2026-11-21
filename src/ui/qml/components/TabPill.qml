// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

T.Button {
    id: pill

    property string glyph: ""
    property bool current: false
    property bool compact: false
    property string shortcut: ""

    implicitWidth: content.implicitWidth + Style.unit * 6
    implicitHeight: Style.px(32)
    font.pixelSize: Style.textBody
    font.weight: pill.current ? Font.DemiBold : Font.Normal
    Accessible.role: Accessible.PageTab
    Accessible.name: pill.text
    Accessible.description: pill.shortcut
    Accessible.selected: pill.current

    Keys.onReturnPressed: pill.clicked()
    Keys.onEnterPressed: pill.clicked()
    Keys.onLeftPressed: pill.nextItemInFocusChain(false).forceActiveFocus(Qt.BacktabFocusReason)
    Keys.onRightPressed: pill.nextItemInFocusChain(true).forceActiveFocus(Qt.TabFocusReason)

    contentItem: Item {
        Row {
            id: content

            anchors.centerIn: parent
            spacing: Style.unit * 1.5

            Glyph {
                anchors.verticalCenter: parent.verticalCenter
                name: pill.glyph
                size: 16
                color: pill.current ? Kirigami.Theme.highlightColor
                    : Qt.alpha(Kirigami.Theme.textColor, pill.hovered ? 0.9 : Style.muted)
            }
            Text {
                id: label

                anchors.verticalCenter: parent.verticalCenter
                visible: !pill.compact
                text: pill.text
                font: pill.font
                color: pill.current ? Kirigami.Theme.highlightColor : Kirigami.Theme.textColor
            }
        }
    }

    background: Rectangle {
        radius: height / 2
        color: pill.current ? Qt.alpha(Kirigami.Theme.highlightColor, Style.tint)
            : Qt.alpha(Kirigami.Theme.textColor, pill.down ? Style.tint : pill.hovered ? Style.hover : 0)
        border.width: pill.visualFocus ? 2 : 0
        border.color: Kirigami.Theme.highlightColor
    }

    QQC2.ToolTip.visible: pill.compact && pill.hovered
    QQC2.ToolTip.text: pill.text
    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
}
