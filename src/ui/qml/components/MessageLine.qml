// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Rectangle {
    id: line

    property string text: ""
    property string tone: "info"
    property string actionText: ""
    property bool dismissible: false
    readonly property color ink: line.tone === "bad" ? Kirigami.Theme.negativeTextColor
        : line.tone === "warn" ? Kirigami.Theme.neutralTextColor
        : line.tone === "good" ? Kirigami.Theme.positiveTextColor : Kirigami.Theme.highlightColor
    signal triggered
    signal dismissed

    Layout.fillWidth: true
    Layout.topMargin: Style.unit
    Layout.bottomMargin: Style.unit * 1.5
    implicitHeight: content.implicitHeight + Style.unit * 3
    radius: Style.radiusSmall
    color: Qt.alpha(line.ink, 0.12)
    border.width: 1
    border.color: Qt.alpha(line.ink, 0.4)
    Accessible.role: line.tone === "bad" || line.tone === "warn" ? Accessible.AlertMessage : Accessible.Note
    Accessible.name: line.text

    RowLayout {
        id: content

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.leftMargin: Style.unit * 2.5
        anchors.rightMargin: Style.unit * 1.5
        spacing: Style.unit * 2

        Glyph {
            Layout.alignment: Qt.AlignTop
            Layout.topMargin: 1
            name: line.tone === "good" ? "check" : line.tone === "info" ? "info" : "warn"
            size: 15
            color: line.ink
        }
        Text {
            Layout.fillWidth: true
            text: line.text
            font.pixelSize: Style.textSmall
            color: Kirigami.Theme.textColor
            wrapMode: Text.Wrap
        }
        LinkButton {
            visible: line.actionText !== ""
            text: line.actionText
            onClicked: line.triggered()
        }
        PushButton {
            visible: line.dismissible
            implicitHeight: 22
            implicitWidth: 22
            quiet: true
            glyph: "close"
            tip: qsTr("Dismiss")
            onClicked: line.dismissed()
        }
    }
}
