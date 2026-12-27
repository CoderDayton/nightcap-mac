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
    // 0 at rest, 1 hovered, 2 pressed.
    readonly property int stage: !button.live ? 0 : button.down ? 2 : button.hovered ? 1 : 0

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
                color: button.ink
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

    // A flat solid face over a soft shadow: the accent for Play, a plain surface for the rest.
    background: Item {
        DropShadow {
            visible: button.live
            pressed: button.down
        }

        Rectangle {
            readonly property color surface: Qt.tint(Kirigami.Theme.backgroundColor,
                Qt.alpha(Kirigami.Theme.textColor, Style.fill))

            anchors.fill: parent
            radius: Style.radius
            color: !button.live ? Qt.alpha(Kirigami.Theme.textColor, Style.hover)
                : button.primary ? Qt.alpha([button.accent, Qt.lighter(button.accent, 1.12),
                    Qt.darker(button.accent, 1.14)][button.stage], Style.face)
                : Qt.alpha(Qt.tint(surface, Qt.alpha(Kirigami.Theme.textColor, [0.1, 0.16, 0.06][button.stage])),
                    Style.face)
            border.width: button.visualFocus ? 2 : 0
            border.color: button.primary ? Kirigami.Theme.highlightedTextColor : button.accent

            Behavior on color {
                ColorAnimation {
                    duration: Style.fast
                }
            }
        }
    }

    QQC2.ToolTip.visible: button.hovered && (button.text === "" || button.tip !== "" || button.blocked !== "")
    QQC2.ToolTip.text: button.blocked !== "" ? button.blocked : button.tip !== "" ? button.tip : button.text
    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
}
