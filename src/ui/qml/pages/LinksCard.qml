// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick

SettingsCard {
    id: card

    readonly property LinksController links: card.backend.links
    readonly property LinksController studioLinks: card.backend.studioLinks
    readonly property LinksController placeFiles: card.backend.placeFiles
    readonly property StudioMenuController menu: card.backend.studioMenu

    // Place files open Studio's own app menu entry, which a hidden one can't do.
    function setPlaceFiles(wanted: bool) {
        if (wanted && !card.menu.shown) {
            card.menu.set(true)
            card.placeFiles.refresh()
        }
        card.placeFiles.set(wanted)
    }

    Component.onCompleted: {
        card.links.refresh()
        card.studioLinks.refresh()
        card.menu.refresh()
        card.placeFiles.refresh()
    }

    lead: [
        SettingRow {
            visible: card.links.available
            label: qsTr("Open Roblox links with Nightcap")
            hint: card.links.other !== "" ? qsTr("They open in %1 now").arg(card.links.other)
                : qsTr("roblox:// and roblox-player: links, like Play buttons on the website")

            Toggle {
                objectName: "openRobloxLinks"
                name: qsTr("Open Roblox links with Nightcap")
                on: card.links.handled
                onFlipped: wanted => card.links.set(wanted)
            }
        },
        SettingRow {
            visible: card.studioLinks.available
            label: qsTr("Open Roblox Studio links with Nightcap")
            hint: card.studioLinks.other !== "" ? qsTr("They open in %1 now").arg(card.studioLinks.other)
                : qsTr("roblox-studio: and roblox-studio-auth: links, like Edit in Studio and signing in")

            Toggle {
                objectName: "openStudioLinks"
                name: qsTr("Open Roblox Studio links with Nightcap")
                on: card.studioLinks.handled
                onFlipped: wanted => card.studioLinks.set(wanted)
            }
        },
        SettingRow {
            visible: card.links.available && (card.placeFiles.available || card.menu.available)
            label: qsTr("Open place files with Nightcap")
            hint: card.placeFiles.other !== "" ? qsTr("They open in %1 now").arg(card.placeFiles.other)
                : card.menu.shown ? qsTr(".rbxl and .rbxlx files open in Roblox Studio")
                : qsTr(".rbxl and .rbxlx files; also shows Nightcap Studio in the app menu")

            Toggle {
                objectName: "openPlaceFiles"
                name: qsTr("Open place files with Nightcap")
                on: card.placeFiles.handled && card.menu.shown
                onFlipped: wanted => card.setPlaceFiles(wanted)
            }
        },
        // The Flatpak's entries are the package's to keep.
        SettingRow {
            visible: card.links.install !== "flatpak"
            enabled: card.menu.available
            label: qsTr("Nightcap Studio in the app menu")
            hint: card.menu.available ? qsTr("Also offers it for .rbxl and .rbxlx files")
                : qsTr("Turn on “In the app menu” below first, then restart Nightcap")

            Toggle {
                objectName: "studioInAppMenu"
                name: qsTr("Show Nightcap Studio in the app menu")
                on: card.menu.shown
                onFlipped: wanted => card.menu.set(wanted)
            }
        },
        NoteLabel {
            visible: !card.links.available && card.links.grant === ""
            width: parent?.width ?? 0
            text: card.links.install === "appimage"
                ? qsTr("Turn on “In the app menu” below; the switches for links and files show here after Nightcap next starts")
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
        Repeater {
            model: [card.links, card.studioLinks, card.placeFiles]

            MessageLine {
                id: problem

                required property LinksController modelData

                visible: problem.modelData.error !== ""
                text: problem.modelData.error
                tone: "bad"
                dismissible: true
                onDismissed: problem.modelData.dismiss()
            }
        },
        MessageLine {
            visible: card.menu.error !== ""
            text: card.menu.error
            tone: "bad"
            dismissible: true
            onDismissed: card.menu.dismiss()
        }
    ]
}
