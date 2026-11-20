// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick

SettingsCard {
    id: card

    readonly property AppInfo app: card.backend.app

    lead: [
        SettingRow {
            label: qsTr("Log folder")
            hint: card.app.logFolder

            PushButton {
                text: qsTr("Open log folder")
                tip: qsTr("Opens the folder that holds Nightcap's logs")
                onClicked: card.app.openLogFolder()
            }
        },
        SettingRow {
            label: qsTr("Recent log")
            hint: qsTr("The last %1 lines, for a bug report").arg(200)

            PushButton {
                text: qsTr("Copy recent log")
                tip: qsTr("Copies the end of the newest log to the clipboard")
                enabled: !card.app.busy
                onClicked: card.app.copyRecentLog()
            }
        },
        MessageLine {
            visible: card.app.note !== ""
            text: card.app.note
            tone: "good"
            dismissible: true
            onDismissed: card.app.dismiss()
        },
        MessageLine {
            visible: card.app.error !== ""
            text: card.app.error
            tone: "bad"
            dismissible: true
            onDismissed: card.app.dismiss()
        }
    ]
}
