// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick

SettingsCard {
    id: card

    readonly property LinksController links: card.backend.links

    Component.onCompleted: card.links.refresh()

    lead: [
        SettingRow {
            visible: card.links.available
            label: qsTr("Open with Nightcap")
            hint: card.links.handled ? qsTr("Join links from the website start the game here")
                : card.links.other !== "" ? qsTr("They open in %1 now").arg(card.links.other)
                : qsTr("No app opens them now")

            Toggle {
                name: qsTr("Open Roblox links with Nightcap")
                on: card.links.handled
                onFlipped: wanted => card.links.set(wanted)
            }
        },
        NoteLabel {
            visible: !card.links.available
            width: parent?.width ?? 0
            text: card.links.install === "flatpak"
                ? qsTr("Pick Nightcap for Roblox links in your desktop's default apps settings")
                : card.links.install === "appimage"
                ? qsTr("Turn on In the app menu under Runtime; the switch shows here after Nightcap next starts")
                : qsTr("Nightcap has no app menu entry for links to open")
            opacity: Style.muted
        },
        MessageLine {
            visible: card.links.error !== ""
            text: card.links.error
            tone: "bad"
            dismissible: true
            onDismissed: card.links.dismiss()
        }
    ]
}
