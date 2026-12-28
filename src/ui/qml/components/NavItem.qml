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
    // The current page's ink: the text color with a hint of the accent, so it reads clearly on its fill.
    readonly property color ink: item.current ? Qt.tint(Style.accentInk, Qt.alpha(Kirigami.Theme.textColor, 0.8))
        : Kirigami.Theme.textColor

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

    // The current page: a soft accent tint with a bar at its left edge that grows in.
    background: Rectangle {
        radius: Style.radius
        color: item.current ? Qt.alpha(Kirigami.Theme.highlightColor, item.hovered ? 0.705 : 0.625)
            : Qt.alpha(Kirigami.Theme.textColor, item.down ? Style.tint : item.hovered ? Style.hover : 0)
        border.width: item.visualFocus ? 2 : item.current ? 1 : 0
        border.color: item.visualFocus ? Kirigami.Theme.highlightColor : Qt.alpha(Kirigami.Theme.highlightColor, 0.5)

        Behavior on color {
            ColorAnimation {
                duration: Style.normal
            }
        }

        Rectangle {
            visible: !item.compact
            anchors.left: parent.left
            anchors.leftMargin: 3
            anchors.verticalCenter: parent.verticalCenter
            width: 3
            height: parent.height * 0.45
            radius: width / 2
            // Lighter than the fill it sits on, so it shows.
            color: Qt.lighter(Kirigami.Theme.highlightColor, 1.3)
            opacity: item.current ? 1 : 0
            scale: item.current ? 1 : 0.2

            Behavior on opacity {
                NumberAnimation {
                    duration: Style.normal
                }
            }
            Behavior on scale {
                NumberAnimation {
                    duration: Style.normal
                    easing.type: Easing.OutBack
                }
            }
        }
    }

    QQC2.ToolTip.visible: item.compact && item.hovered
    QQC2.ToolTip.text: item.shortcut !== "" ? qsTr("%1 (%2)").arg(item.text).arg(item.shortcut) : item.text
    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
}
