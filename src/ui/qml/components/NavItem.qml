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
    implicitHeight: Style.px(36)
    font.pixelSize: Style.textBody
    font.weight: item.current ? Font.DemiBold : Font.Medium
    // Gives a little under the pointer, and springs back.
    scale: item.down ? 0.985 : 1
    Accessible.role: Accessible.PageTab
    Accessible.name: item.text
    Accessible.description: item.shortcut
    Accessible.selected: item.current

    Keys.onReturnPressed: item.clicked()
    Keys.onEnterPressed: item.clicked()
    Keys.onUpPressed: item.nextItemInFocusChain(false).forceActiveFocus(Qt.BacktabFocusReason)
    Keys.onDownPressed: item.nextItemInFocusChain(true).forceActiveFocus(Qt.TabFocusReason)

    Behavior on scale {
        NumberAnimation {
            duration: Style.fast
            easing.type: Easing.OutQuad
        }
    }

    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }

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
                color: item.current ? item.ink : Qt.alpha(item.ink, item.hovered ? 0.95 : 0.72)

                Behavior on color {
                    ColorAnimation {
                        duration: Style.fast
                    }
                }
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                visible: !item.compact
                text: item.text
                font: item.font
                color: item.current ? item.ink : Qt.alpha(item.ink, item.hovered ? 1 : 0.88)

                Behavior on color {
                    ColorAnimation {
                        duration: Style.fast
                    }
                }
            }
        }
    }

    // The current page: a solid accent face, like Play. It and the entry under the pointer lift off the bar.
    background: Item {
        DropShadow {
            pressed: item.down
            opacity: item.current || item.hovered ? 1 : 0

            Behavior on opacity {
                NumberAnimation {
                    duration: Style.normal
                }
            }
        }
        Rectangle {
            readonly property color lifted: item.current
                ? (item.hovered ? Qt.lighter(Kirigami.Theme.highlightColor, 1.12) : Kirigami.Theme.highlightColor)
                : Qt.tint(Kirigami.Theme.backgroundColor,
                    Qt.alpha(Kirigami.Theme.textColor, item.down ? Style.tint : Style.hover))

            anchors.fill: parent
            radius: Style.radius
            color: Qt.alpha(lifted, item.current || item.hovered || item.down ? Style.face : 0)
            border.width: item.visualFocus ? 2 : 0
            border.color: item.current ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.highlightColor

            Behavior on color {
                ColorAnimation {
                    duration: Style.normal
                }
            }
        }
    }

    QQC2.ToolTip.visible: item.compact && item.hovered
    QQC2.ToolTip.text: item.shortcut !== "" ? qsTr("%1 (%2)").arg(item.text).arg(item.shortcut) : item.text
    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
}
