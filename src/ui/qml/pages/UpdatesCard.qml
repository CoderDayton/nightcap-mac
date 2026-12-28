// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

SettingsCard {
    id: card

    readonly property UpdatesController updates: card.backend.updates
    readonly property UpdatesController studio: card.backend.studio.updates
    readonly property NightcapUpdatesController nightcap: card.backend.nightcapUpdates

    // Nightcap's own switch, shown below its version so each half reads version, then updates.
    readonly property string nightcapKey: "updates.nightcap_automatic"
    readonly property int nightcapRow: {
        const rows = card.owner.rows
        for (let index = 0; index < rows.count; ++index) {
            if (rows.value(index, "keys").indexOf(card.nightcapKey) >= 0)
                return index
        }
        return -1
    }

    Component.onCompleted: {
        card.updates.load()
        card.studio.load()
        card.nightcap.load()
    }

    hiddenKeys: [card.nightcapKey]

    lead: [
        SettingRow {
            heading: qsTr("Roblox")
            first: true
            label: qsTr("Version")

            // Takes the row's spare width, so the button stays at the edge.
            Words {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignRight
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
        },
        SettingRow {
            objectName: "studioVersion"
            visible: card.studio.installedName !== ""
            label: qsTr("Studio version")

            Words {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignRight
                text: card.studio.installed
            }
            PushButton {
                text: card.studio.checking ? qsTr("Checking…") : qsTr("Check now")
                tip: qsTr("Asks Roblox for its newest Studio build for Mac")
                enabled: card.studio.canCheck
                onClicked: card.studio.check()
            }
        },
        MessageLine {
            visible: card.studio.message !== ""
            text: card.studio.message
            tone: "good"
            dismissible: true
            onDismissed: card.studio.dismiss()
        },
        MessageLine {
            visible: card.studio.error !== ""
            text: card.studio.error
            tone: "bad"
            dismissible: true
            onDismissed: card.studio.dismiss()
        }
    ]

    trail: [
        SettingRow {
            objectName: "nightcapVersion"
            heading: qsTr("Nightcap")
            label: qsTr("Version")
            hint: card.nightcap.installKind

            Words {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignRight
                text: qsTr("Nightcap %1").arg(card.nightcap.version)
            }
            // Checks for a release, or installs one once it's found.
            PushButton {
                readonly property bool installs: card.nightcap.canInstall || card.nightcap.installing

                objectName: installs ? "nightcapUpdate" : "nightcapCheck"
                primary: installs
                text: card.nightcap.installing ? qsTr("Updating…")
                    : installs ? qsTr("Update to %1").arg(card.nightcap.latest)
                    : card.nightcap.checking ? qsTr("Checking…") : qsTr("Check now")
                tip: !installs ? qsTr("Asks GitHub for the newest Nightcap release")
                    : card.nightcap.kind === "appimage" ? qsTr("Downloads the new AppImage and puts it in place of this one")
                    : qsTr("Downloads the new package and installs it; your desktop asks for your password")
                enabled: installs ? card.nightcap.canInstall : card.nightcap.canCheck
                onClicked: installs ? card.nightcap.install() : card.nightcap.check()
            }
        },
        Meter {
            visible: card.nightcap.installing
            width: parent?.width ?? 0
            percent: card.nightcap.percent
            name: qsTr("Nightcap update")
            detail: card.nightcap.progress
        },
        MessageLine {
            objectName: "nightcapNote"
            visible: card.nightcap.newer && !card.nightcap.canInstall && !card.nightcap.restartNeeded
                     && card.nightcap.note !== ""
            text: card.nightcap.command !== ""
                  ? qsTr("Nightcap %1 is out. %2 Run: %3").arg(card.nightcap.latest).arg(card.nightcap.note)
                        .arg(card.nightcap.command)
                  : qsTr("Nightcap %1 is out. %2").arg(card.nightcap.latest).arg(card.nightcap.note)
            actionText: card.nightcap.command !== "" ? qsTr("Copy command")
                        : card.nightcap.page !== "" ? qsTr("Open release page") : ""
            onTriggered: {
                if (card.nightcap.command !== "") {
                    card.backend.desktop.copy(card.nightcap.command)
                    card.backend.say(qsTr("Copied the update command"))
                } else {
                    card.backend.desktop.openUrl(card.nightcap.page)
                }
            }
        },
        MessageLine {
            visible: card.nightcap.message !== ""
            text: card.nightcap.message
            tone: "good"
            dismissible: !card.nightcap.restartNeeded
            onDismissed: card.nightcap.dismiss()
        },
        MessageLine {
            visible: card.nightcap.error !== ""
            text: card.nightcap.error
            tone: "bad"
            dismissible: true
            onDismissed: card.nightcap.dismiss()
        },
        SettingRow {
            id: nightcapAuto

            visible: card.nightcapRow >= 0
            item: card.nightcapRow >= 0 ? card.owner.rows.value(card.nightcapRow, "items")[0] as SettingItem : null
            label: card.nightcapRow >= 0 ? card.owner.rows.value(card.nightcapRow, "label") : ""
            hint: card.nightcapRow >= 0 ? card.owner.rows.value(card.nightcapRow, "note") : ""

            SettingControl {
                setting: nightcapAuto.item
            }
        }
    ]
}
