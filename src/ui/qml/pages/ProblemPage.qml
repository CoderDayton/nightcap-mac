// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Item {
    id: page

    required property Backend backend

    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(page.width - Style.page * 2, 520)
        spacing: Style.unit * 3

        Glyph {
            Layout.alignment: Qt.AlignHCenter
            name: "warn"
            size: 36
            color: Kirigami.Theme.neutralTextColor
        }
        Words {
            Layout.fillWidth: true
            text: qsTr("The settings file has a problem")
            font.pixelSize: Style.textTitle
            font.weight: Font.Bold
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            Accessible.role: Accessible.Heading
        }
        Words {
            Layout.fillWidth: true
            text: page.backend.config.problem
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
        }
        Words {
            Layout.fillWidth: true
            text: qsTr("Fix or remove this file, then open Settings again:")
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            opacity: Style.muted
        }
        Words {
            Layout.fillWidth: true
            text: page.backend.config.file
            font.family: "monospace"
            font.pixelSize: Style.textSmall
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WrapAnywhere
        }
        PushButton {
            Layout.alignment: Qt.AlignHCenter
            text: qsTr("Show the file")
            tip: qsTr("Opens the folder that holds the settings file")
            onClicked: page.backend.desktop.showInFolder(page.backend.config.file)
        }
    }
}
