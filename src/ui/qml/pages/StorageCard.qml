// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick

SettingsCard {
    id: card

    readonly property StorageController storage: card.backend.storage
    readonly property SettingItem folder: card.backend.config.item("config_folder")

    hiddenKeys: ["roblox_cache", "config_folder"]
    Component.onCompleted: card.storage.measure()

    Connections {
        target: card.backend
        function onClearCacheRequested() {
            confirm.open()
        }
    }

    lead: [
        SettingRow {
            label: qsTr("Roblox cache")
            hint: card.storage.usage
            rowKey: "roblox_cache"

            PushButton {
                text: qsTr("Clear…")
                tip: qsTr("Deletes the game assets Roblox has downloaded")
                enabled: card.storage.canClear
                onClicked: confirm.open()
            }
        },
        SettingRow {
            label: qsTr("Config folder")
            hint: card.folder?.help ?? ""
            rowKey: "config_folder"

            PushButton {
                text: qsTr("Open")
                tip: card.folder?.label ?? ""
                onClicked: card.folder.trigger()
            }
        },
        MessageLine {
            visible: card.storage.message !== ""
            text: card.storage.message
            tone: "good"
            dismissible: true
            onDismissed: card.storage.dismiss()
        },
        MessageLine {
            visible: card.storage.error !== ""
            text: card.storage.error
            tone: "bad"
            dismissible: true
            onDismissed: card.storage.dismiss()
        }
    ]

    Ask {
        id: confirm

        heading: qsTr("Clear Roblox cache?")
        text: qsTr("Roblox downloads game assets again the next time you join a game. Settings and sign-in are kept.")
        acceptText: qsTr("Clear")
        destructive: true
        onAccepted: card.storage.clear()
    }
}
