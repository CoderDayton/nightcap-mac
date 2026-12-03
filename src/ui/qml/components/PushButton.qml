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

    implicitWidth: Math.max(Style.control, implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: Style.control
    leftPadding: control.text === "" ? 0 : Style.unit * 3
    rightPadding: leftPadding
    font.pixelSize: Style.textBody
    font.weight: control.primary ? Font.DemiBold : Font.Normal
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
                color: control.ink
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

    background: Rectangle {
        radius: Style.radiusSmall
        color: !control.enabled ? Qt.alpha(Kirigami.Theme.textColor, control.quiet ? 0 : Style.hover)
            : control.primary
            ? Qt.alpha(Kirigami.Theme.highlightColor, control.down ? 0.8 : control.hovered ? 0.9 : 1)
            : Qt.alpha(control.tone, control.down ? Style.tint : control.hovered ? Style.hover
                : control.quiet ? 0 : Style.fill)
        border.width: control.visualFocus ? 2 : control.quiet || control.primary && control.enabled ? 0 : 1
        border.color: control.visualFocus ? Kirigami.Theme.highlightColor
            : Qt.alpha(control.enabled ? control.tone : Kirigami.Theme.textColor, Style.hairline)
    }

    QQC2.ToolTip.visible: control.tip !== "" && control.text === "" && control.hovered
    QQC2.ToolTip.text: control.tip
    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
}
