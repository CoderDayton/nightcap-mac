// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

SettingsCard {
    id: card

    readonly property FontController font: card.backend.font

    hiddenKeys: ["font"]
    Component.onCompleted: card.font.load()

    headerItems: [
        PushButton {
            text: qsTr("Open folder")
            tip: qsTr("Show the font Nightcap gives Roblox")
            onClicked: card.backend.desktop.openFolder(card.font.folder)
        },
        PushButton {
            text: qsTr("Choose…")
            tip: qsTr("Pick a .ttf or .otf file to use in Roblox")
            enabled: !card.font.busy
            onClicked: picker.active = true
        },
        PushButton {
            text: qsTr("Remove")
            tip: qsTr("Go back to Roblox's fonts")
            enabled: card.font.installed && !card.font.busy
            onClicked: card.font.remove()
        }
    ]

    lead: [
        SettingRow {
            label: qsTr("In use")
            fill: true

            Words {
                Layout.fillWidth: true
                // At the edge, as every other row's value is.
                horizontalAlignment: Text.AlignRight
                text: card.font.installed ? qsTr("%1 · The quick brown fox").arg(card.font.family) : card.font.family
                font.family: sample.status === FontLoader.Ready ? sample.name : Kirigami.Theme.defaultFont.family
                font.pixelSize: card.font.installed ? Style.px(16) : Style.textBody
                elide: Text.ElideRight
                Accessible.name: qsTr("Font in use: %1").arg(card.font.family)
            }
        },
        MessageLine {
            visible: card.font.error !== ""
            text: card.font.error
            tone: "bad"
            dismissible: true
            onDismissed: card.font.dismiss()
        }
    ]

    FontLoader {
        id: sample

        source: card.font.file
    }

    Loader {
        id: picker

        active: false
        sourceComponent: SystemFileDialog {
            title: qsTr("Choose a Font")
            nameFilters: [qsTr("Fonts (*.ttf *.otf *.TTF *.OTF)")]
            Component.onCompleted: open()
            onAccepted: {
                card.font.choose(selectedFile)
                picker.active = false
            }
            onRejected: picker.active = false
        }
    }
}
