// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// A strip over the top of Home while Roblox or Nightcap is out of date. It floats: nothing under it moves.
// One line, Roblox first; Nightcap follows once Roblox is current.
Rectangle {
    id: banner

    required property Backend backend
    // False away from Home.
    property bool shown: true
    property bool narrow: false
    readonly property UpdatesController updates: banner.backend.updates
    readonly property NightcapUpdatesController nightcap: banner.backend.nightcapUpdates
    readonly property bool playing: banner.backend.restart.running || banner.backend.launch.starting

    readonly property bool installed: banner.updates.known && !banner.updates.notInstalled

    // "" shows nothing. Home's Download button covers a missing Roblox, and its meter a download.
    readonly property string status: banner.updates.downloading ? ""
        : banner.updates.needsNightcap && banner.installed
            ? (banner.nightcap.installing ? "installing" : banner.nightcap.restartNeeded ? ""
               : banner.nightcap.newer ? "needsNightcapOut" : banner.nightcap.latest !== "" ? "needsNightcap" : "")
        // A build that failed its test launch leaves the strip to the Nightcap that may run it, and once its
        // notice is read, isn't offered again.
        : banner.updates.newer !== "" && banner.installed && !(banner.updates.newestRejected && banner.nightcap.newer)
            && !banner.updates.rejectionSeen
            ? (banner.updates.required ? "tooOld" : "roblox")
        : banner.nightcap.installing ? "installing"
        : banner.nightcap.newer && !banner.nightcap.restartNeeded ? "nightcap"
        : ""
    readonly property bool urgent: banner.status === "tooOld"
    readonly property bool forRoblox: banner.status === "roblox" || banner.status === "tooOld"
    readonly property bool forNightcap: banner.status === "nightcap" || banner.status === "needsNightcapOut"
    // The button would install something, which waits for the game to close.
    readonly property bool waiting: banner.playing
        && (banner.forRoblox || banner.forNightcap && banner.nightcap.canInstall)
    readonly property string headline: {
        switch (banner.status) {
        case "roblox": return qsTr("Roblox %1 is out").arg(banner.updates.newer)
        case "tooOld": return qsTr("Roblox %1 is too old to join games").arg(banner.updates.installedName)
        case "needsNightcapOut":
            return qsTr("Roblox %1 needs Nightcap %2").arg(banner.updates.newer).arg(banner.nightcap.latest)
        case "needsNightcap":
            return qsTr("Roblox %1 needs a Nightcap update that isn't out yet").arg(banner.updates.newer)
        case "installing": return qsTr("Updating Nightcap…")
        case "nightcap": return qsTr("Nightcap %1 is out").arg(banner.nightcap.latest)
        default: return ""
        }
    }
    readonly property string detail: banner.status === "installing" ? banner.nightcap.progress
        : banner.waiting ? qsTr("Update once the game closes")
        : banner.forNightcap && banner.nightcap.installFailed ? qsTr("The update failed")
        : banner.status === "roblox" ? qsTr("You have %1").arg(banner.updates.installedName)
        : banner.status === "tooOld" ? qsTr("Roblox %1 is out").arg(banner.updates.newer)
        : banner.status === "nightcap" ? qsTr("You have %1").arg(banner.nightcap.version)
        : ""
    readonly property color tone: banner.urgent ? Kirigami.Theme.negativeTextColor : Kirigami.Theme.highlightColor
    // The dock's dot: orange while an update waits, red when you can't join.
    readonly property color dot: banner.urgent ? Kirigami.Theme.negativeTextColor : Kirigami.Theme.neutralTextColor

    // "How to update" asks for the Updates card.
    signal openUpdates()

    visible: banner.shown && banner.status !== ""
    implicitHeight: Style.px(44)
    color: Qt.tint(Kirigami.Theme.backgroundColor, Qt.alpha(banner.tone, 0.2))
    Accessible.role: Accessible.Notification
    Accessible.name: banner.headline

    // Clicks and hover on the strip stay off the page under it.
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        hoverEnabled: true
    }
    Rectangle {
        width: parent.width
        height: 1
        color: Qt.alpha(banner.tone, 0.5)
    }
    Rectangle {
        anchors.bottom: parent.bottom
        width: parent.width
        height: 1
        color: Qt.alpha(banner.tone, 0.5)
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: Style.unit * 5
        anchors.rightMargin: Style.unit * 4
        spacing: Style.unit * 3

        Rectangle {
            implicitWidth: Style.px(16)
            implicitHeight: Style.px(16)
            radius: width / 2
            color: Qt.alpha(banner.dot, 0.18)

            Rectangle {
                anchors.centerIn: parent
                width: Style.px(8)
                height: width
                radius: width / 2
                color: banner.dot
            }
        }
        Words {
            objectName: "bannerHeadline"
            // The detail takes the slack; without it the headline does.
            Layout.fillWidth: !detailLine.visible
            Layout.minimumWidth: 0
            text: banner.headline
            elide: Text.ElideRight
            maximumLineCount: 1
            font.pixelSize: Style.textBody
            font.weight: Font.DemiBold
        }
        Words {
            id: detailLine

            objectName: "bannerDetail"
            visible: !banner.narrow && banner.detail !== ""
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            text: banner.detail
            elide: Text.ElideRight
            maximumLineCount: 1
            font.pixelSize: Style.textSmall
            color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
        }
        // Flat, not the dock's Play button: Play stays the only accent button in the window.
        PushButton {
            id: button

            objectName: "bannerButton"
            visible: banner.forRoblox || banner.forNightcap
            // Installs where Nightcap can; otherwise opens the Updates card, like the dock's link.
            text: qsTr("Update")
            enabled: !banner.waiting && (!banner.forRoblox || banner.updates.canDownload)
            onClicked: {
                if (banner.forRoblox)
                    banner.updates.download()
                else if (banner.nightcap.canInstall)
                    banner.nightcap.install()
                else
                    banner.openUpdates()
            }
        }
    }
}
