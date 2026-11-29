// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

DialogFrame {
    id: dialog

    below: Rectangle {
        Layout.fillWidth: true
        Layout.topMargin: Style.unit * 3
        visible: dialog.session.details !== ""
        implicitHeight: Math.min(detailsText.implicitHeight, 160) + Style.unit * 5
        radius: Style.radiusSmall
        color: Qt.alpha(Kirigami.Theme.textColor, Style.fill)
        border.color: Qt.alpha(Kirigami.Theme.textColor, Style.hairline)
        clip: true

        Words {
            id: detailsText

            anchors.fill: parent
            anchors.margins: Style.unit * 2.5
            text: dialog.session.details
            font.family: "monospace"
            font.pixelSize: Style.textSmall
            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
            elide: Text.ElideRight
            opacity: 0.8
            Accessible.name: qsTr("Details")
            Accessible.description: text
        }
    }

    actions: [
        PushButton {
            text: dialog.session.copied ? qsTr("Copied") : qsTr("Copy details")
            tip: qsTr("Copies the message for a bug report")
            onClicked: dialog.session.copyDetails()
        },
        PushButton {
            visible: dialog.session.hasLogFolder
            text: qsTr("Open log folder")
            tip: qsTr("Opens the folder that holds Nightcap's logs")
            onClicked: dialog.session.openLogFolder()
        },
        Item {
            Layout.fillWidth: true
        },
        PushButton {
            text: qsTr("Close")
            primary: true
            focus: true
            tip: qsTr("Closes this message")
            onClicked: dialog.session.close()
        }
    ]
}
