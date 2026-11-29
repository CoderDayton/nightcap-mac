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
    readonly property color ink: button.primary ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor

    implicitHeight: Style.px(40)
    implicitWidth: row.implicitWidth + Style.unit * (button.text === "" ? 6 : 10)
    font.pixelSize: Style.textBody
    font.weight: Font.DemiBold
    opacity: button.live ? 1 : Style.dim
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
                size: button.primary ? 15 : 18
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

    background: Rectangle {
        radius: Style.radius
        color: button.primary
            ? Qt.alpha(Kirigami.Theme.highlightColor, !button.live ? 1 : button.down ? 0.8 : button.hovered ? 0.9 : 1)
            : Qt.alpha(Kirigami.Theme.highlightColor, !button.live ? 0.06 : button.down ? 0.22 : button.hovered ? 0.14 : 0.06)
        border.width: button.visualFocus ? 2 : button.primary ? 0 : 1
        border.color: button.visualFocus && button.primary ? Kirigami.Theme.highlightedTextColor
            : Kirigami.Theme.highlightColor
    }

    QQC2.ToolTip.visible: button.hovered && (button.text === "" || button.tip !== "" || button.blocked !== "")
    QQC2.ToolTip.text: button.blocked !== "" ? button.blocked : button.tip !== "" ? button.tip : button.text
    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
}
