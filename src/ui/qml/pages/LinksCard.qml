// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick

SettingsCard {
    id: card

    property bool studio: false
    readonly property LinksController links: card.studio ? card.backend.studioLinks : card.backend.links

    Component.onCompleted: card.links.refresh()

    lead: [
        SettingRow {
            visible: card.links.available
            label: qsTr("Open with Nightcap")
            hint: card.links.handled ? (card.studio ? qsTr("Your browser hands the sign-in to Studio here")
                    : qsTr("Join links from the website start the game here"))
                : card.links.other !== "" ? qsTr("They open in %1 now").arg(card.links.other)
                : card.studio ? qsTr("Your browser asks which app to use, or picks one")
                : qsTr("No app opens them now")

            Toggle {
                name: card.studio ? qsTr("Open Studio sign-in links with Nightcap")
                    : qsTr("Open Roblox links with Nightcap")
                on: card.links.handled
                onFlipped: wanted => card.links.set(wanted)
            }
        },
        NoteLabel {
            visible: !card.links.available && card.links.grant === ""
            width: parent?.width ?? 0
            text: card.links.install === "appimage"
                ? qsTr("Turn on In the app menu under Runtime; the switch shows here after Nightcap next starts")
                : qsTr("Nightcap has no app menu entry for links to open")
            opacity: Style.muted
        },
        MessageLine {
            objectName: "linksGrant"
            visible: !card.links.available && card.links.grant !== ""
            text: qsTr("Nightcap's sandbox can't change your default apps. Allow it once, then restart Nightcap: %1")
                .arg(card.links.grant)
            tone: "info"
            actionText: qsTr("Copy command")
            onTriggered: {
                card.backend.desktop.copy(card.links.grant)
                card.backend.say(qsTr("Copied the command"))
            }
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
