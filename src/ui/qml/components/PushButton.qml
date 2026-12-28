// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

T.Button {
    id: control

    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }

    property bool primary: false
    property bool danger: false
    property bool quiet: false
    property string glyph: ""
    property string tip: ""
    readonly property color ink: !control.enabled ? Qt.alpha(Kirigami.Theme.textColor, Style.muted)
        : control.primary ? Kirigami.Theme.highlightedTextColor
        : control.danger ? Kirigami.Theme.negativeTextColor : Kirigami.Theme.textColor
    readonly property color tone: control.danger ? Kirigami.Theme.negativeTextColor : Kirigami.Theme.textColor
    // 0 at rest, 1 hovered, 2 pressed.
    readonly property int stage: !control.enabled ? 0 : control.down ? 2 : control.hovered ? 1 : 0

    hoverEnabled: true
    implicitWidth: Math.max(Style.control, implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: Style.control
    leftPadding: control.text === "" ? 0 : Style.unit * 3
    rightPadding: leftPadding
    font.pixelSize: Style.textBody
    font.weight: control.primary ? Font.DemiBold : Font.Medium
    Accessible.name: control.text !== "" ? control.text : control.tip
    Accessible.description: control.text !== "" ? control.tip : ""

    Keys.onReturnPressed: control.clicked()
    Keys.onEnterPressed: control.clicked()

    contentItem: Item {
        implicitWidth: content.implicitWidth
        implicitHeight: content.implicitHeight

        Row {
            id: content

            objectName: "content"
            anchors.centerIn: parent
            spacing: Style.unit * 1.5

            Glyph {
                anchors.verticalCenter: parent.verticalCenter
                visible: control.glyph !== ""
                name: control.glyph
                size: 15
                // A plain button's icon carries the accent; its words stay neutral.
                color: control.enabled && !control.primary && !control.danger && control.text !== "" ? Style.accentInk
                    : control.ink
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                visible: control.text !== ""
                text: control.text
                font: control.font
                color: control.ink
            }
        }
    }

    // Flat faces that brighten on hover and press in (darker) when pressed. Primary: the accent itself. Plain and
    // danger: a face clearly lighter than whatever it sits on, red-tinted for danger. Quiet: no face until hovered.
    background: Rectangle {
        objectName: "buttonFace"
        radius: Style.radiusSmall
        color: control.primary && control.enabled
            ? [Kirigami.Theme.highlightColor, Qt.lighter(Kirigami.Theme.highlightColor, 1.12),
               Qt.darker(Kirigami.Theme.highlightColor, 1.14)][control.stage]
            : !control.enabled ? Qt.alpha(Kirigami.Theme.textColor, control.quiet ? 0 : 0.04)
            : Qt.alpha(control.tone, [control.quiet ? 0 : Style.face, Style.faceHover, Style.facePressed][control.stage])
        border.width: control.visualFocus ? 2 : control.primary && control.enabled || control.quiet ? 0 : 1
        border.color: control.visualFocus ? Kirigami.Theme.highlightColor
            : Qt.alpha(control.tone, !control.enabled ? 0.08 : control.danger ? [0.35, 0.5, 0.35][control.stage]
                       : [Style.hairline, 0.26, 0.12][control.stage])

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

    QQC2.ToolTip.visible: control.tip !== "" && control.text === "" && control.hovered
    QQC2.ToolTip.text: control.tip
    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
}
