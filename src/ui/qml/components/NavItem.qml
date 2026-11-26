// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

T.Button {
    id: item

    property string glyph: ""
    property bool current: false
    property bool compact: false
    property string shortcut: ""
    readonly property color ink: item.current ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor

    implicitWidth: item.compact ? Style.px(40) : row.implicitWidth + Style.unit * 6
    implicitHeight: Style.px(38)
    font.pixelSize: Style.textBody
    font.weight: item.current ? Font.DemiBold : Font.Medium
    Accessible.role: Accessible.PageTab
    Accessible.name: item.text
    Accessible.description: item.shortcut
    Accessible.selected: item.current

    Keys.onReturnPressed: item.clicked()
    Keys.onEnterPressed: item.clicked()
    Keys.onUpPressed: item.nextItemInFocusChain(false).forceActiveFocus(Qt.BacktabFocusReason)
    Keys.onDownPressed: item.nextItemInFocusChain(true).forceActiveFocus(Qt.TabFocusReason)

    contentItem: Item {
        Row {
            id: row

            x: item.compact ? (parent.width - width) / 2 : Style.unit * 3
            anchors.verticalCenter: parent.verticalCenter
            spacing: Style.unit * 3

            Glyph {
                anchors.verticalCenter: parent.verticalCenter
                name: item.glyph
                size: 18
                color: item.current ? item.ink : Qt.alpha(item.ink, item.hovered ? 0.95 : 0.78)
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                visible: !item.compact
                text: item.text
                font: item.font
                color: item.ink
            }
        }
    }

    background: Rectangle {
        radius: Style.radius
        color: item.current ? Kirigami.Theme.highlightColor
            : Qt.alpha(Kirigami.Theme.textColor, item.down ? Style.tint : item.hovered ? Style.hover : 0)
        border.width: item.visualFocus ? 2 : 0
        border.color: item.current ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.highlightColor
    }

    QQC2.ToolTip.visible: item.compact && item.hovered
    QQC2.ToolTip.text: item.shortcut !== "" ? qsTr("%1 (%2)").arg(item.text).arg(item.shortcut) : item.text
    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
}
