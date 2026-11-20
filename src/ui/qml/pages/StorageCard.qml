// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick

SettingsCard {
    id: card

    readonly property StorageController storage: card.backend.storage

    hiddenKeys: ["roblox_cache"]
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
