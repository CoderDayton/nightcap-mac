// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

// Play, Play in VR and Download in the launch dock.
T.Button {
    id: button

    property string glyph: ""
    property bool primary: false
    property string tip: ""
    // Set when the button can't be used: it stays hoverable so the reason shows as its tooltip.
    property string blocked: ""
    readonly property bool live: button.enabled && button.blocked === ""
    readonly property color ink: !button.live ? Qt.alpha(Kirigami.Theme.textColor, Style.muted)
        : button.primary ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor
    readonly property color accent: Kirigami.Theme.highlightColor
    readonly property bool raised: button.primary && button.live

    HoverHandler {
        objectName: "pointer"
        cursorShape: button.live ? Qt.PointingHandCursor : Qt.ArrowCursor
    }

    // A press sinks the button a little.
    scale: button.down ? 0.98 : 1

    Behavior on scale {
        NumberAnimation {
            duration: Style.fast
        }
    }

    implicitHeight: Style.px(44)
    implicitWidth: row.implicitWidth + Style.unit * (button.text === "" ? 6 : 10)
    font.pixelSize: button.primary ? Style.textBody + 1 : Style.textBody
    font.weight: Font.DemiBold
    Accessible.name: button.text !== "" ? button.text : button.tip
    Accessible.description: button.blocked !== "" ? button.blocked : button.tip

    Keys.onReturnPressed: button.clicked()
    Keys.onEnterPressed: button.clicked()

    contentItem: Item {
        Row {
            id: row

            anchors.centerIn: parent
            spacing: Style.unit * 2

            Glyph {
                anchors.verticalCenter: parent.verticalCenter
                visible: button.glyph !== ""
                name: button.glyph
                size: button.primary ? 17 : 18
                // The headset in the accent, tying Play in VR to Play beside it.
                color: button.live && !button.primary ? Style.accentInk : button.ink
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                visible: button.text !== ""
                text: button.text
                font: button.font
                color: button.ink
            }
        }
    }

    background: Item {
        // A soft shadow under Play: two offset layers, as the software renderer has no blur.
        Rectangle {
            visible: button.raised
            anchors.fill: parent
            anchors.topMargin: 3
            anchors.bottomMargin: button.down ? -1 : -3
            radius: Style.radius + 1
            color: Qt.alpha("black", 0.18)
        }
        Rectangle {
            visible: button.raised
            anchors.fill: parent
            anchors.topMargin: 1
            anchors.bottomMargin: button.down ? 0 : -1
            radius: Style.radius
            color: Qt.alpha("black", 0.28)
        }

        Rectangle {
            id: face

            anchors.fill: parent
            radius: Style.radius
            // Play: lit from above, brighter on hover and darker while pressed. The rest: a quiet surface.
            gradient: button.raised ? lit : null
            color: !button.live ? Qt.alpha(Kirigami.Theme.textColor, Style.hover)
                : Qt.alpha(Kirigami.Theme.textColor, button.down ? 0.14 : button.hovered ? 0.1 : 0.05)
            border.width: button.visualFocus ? 2 : button.raised ? 0 : 1
            border.color: button.visualFocus && button.primary ? Kirigami.Theme.highlightedTextColor
                : button.visualFocus || (button.live && button.hovered) ? button.accent
                : Qt.alpha(Kirigami.Theme.textColor, button.live ? 0.2 : Style.hairline)

            Gradient {
                id: lit

                GradientStop {
                    position: 0
                    color: button.down ? button.accent : Qt.lighter(button.accent, button.hovered ? 1.32 : 1.2)
                }
                GradientStop {
                    position: 1
                    color: button.down ? Qt.darker(button.accent, 1.12) : Qt.lighter(button.accent, button.hovered ? 1.08 : 1)
                }
            }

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

            // Light catching the top edge.
            Rectangle {
                visible: button.raised && !button.down
                x: Style.radius
                y: 1
                width: parent.width - Style.radius * 2
                height: 1
                color: Qt.alpha("white", 0.22)
            }
        }
    }

    QQC2.ToolTip.visible: button.hovered && (button.text === "" || button.tip !== "" || button.blocked !== "")
    QQC2.ToolTip.text: button.blocked !== "" ? button.blocked : button.tip !== "" ? button.tip : button.text
    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
}
