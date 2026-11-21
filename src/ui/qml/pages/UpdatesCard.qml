// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick

SettingsCard {
    id: card

    readonly property UpdatesController updates: card.backend.updates

    Component.onCompleted: card.updates.load()

    lead: [
        SettingRow {
            label: qsTr("Installed")

            Words {
                text: card.updates.installed
            }
            PushButton {
                text: card.updates.checking ? qsTr("Checking…") : qsTr("Check now")
                tip: qsTr("Asks Roblox for its newest Mac build")
                enabled: card.updates.canCheck
                onClicked: card.updates.check()
            }
        },
        MessageLine {
            visible: card.updates.message !== ""
            text: card.updates.message
            tone: "good"
            dismissible: true
            onDismissed: card.updates.dismiss()
        },
        MessageLine {
            visible: card.updates.error !== ""
            text: card.updates.error
            tone: "bad"
            dismissible: true
            onDismissed: card.updates.dismiss()
        }
    ]
}
