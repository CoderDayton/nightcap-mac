// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// A strip across the top of every page while Nightcap is out of date, the only place that says so. Each app's
// Home shows that app's update in it first; Nightcap follows once the app is current.
Rectangle {
    id: banner

    required property Backend backend
    // "player" or "studio".
    property string side: "player"
    readonly property bool player: banner.side === "player"
    // True on Home, where the app's own update shows here too. The dock has it on every page.
    property bool roblox: true
    property bool narrow: false
    readonly property StudioController studio: banner.backend.studio
    readonly property UpdatesController updates: banner.player ? banner.backend.updates : banner.studio.updates
    readonly property NightcapUpdatesController nightcap: banner.backend.nightcapUpdates
    readonly property bool playing: banner.backend.restart.running || banner.backend.launch.starting
    readonly property bool inUse: banner.player ? banner.playing : banner.studio.running || banner.studio.starting

    readonly property bool installed: banner.updates.known && !banner.updates.notInstalled

    // "" shows nothing. Home's Download button covers a missing Roblox, and its meter a download.
    readonly property string status: banner.roblox && banner.updates.downloading ? ""
        : banner.roblox && banner.updates.newer !== "" && banner.installed ? (banner.updates.required ? "tooOld" : "roblox")
        : banner.nightcap.restartNeeded ? "restart"
        : banner.nightcap.installing ? "installing"
        : banner.nightcap.newer ? "nightcap"
        : ""
    readonly property bool urgent: banner.status === "tooOld"
    readonly property bool forRoblox: banner.status === "roblox" || banner.status === "tooOld"
    readonly property bool forNightcap: banner.status === "nightcap"
    // The button would install something, which waits for the game to close.
    readonly property bool waiting: banner.forRoblox ? banner.inUse
        : banner.playing && banner.forNightcap && banner.nightcap.canInstall
    readonly property string headline: {
        switch (banner.status) {
        case "roblox": return (banner.player ? qsTr("Roblox %1 is out") : qsTr("Roblox Studio %1 is out")).arg(banner.updates.newer)
        case "tooOld": return qsTr("Roblox %1 is too old to join games").arg(banner.updates.installedName)
        case "restart": return qsTr("Restart Nightcap to use %1").arg(banner.nightcap.latest)
        case "installing": return qsTr("Updating Nightcap…")
        case "nightcap": return qsTr("Nightcap %1 is out").arg(banner.nightcap.latest)
        default: return ""
        }
    }
    readonly property string detail: banner.status === "installing" ? banner.nightcap.progress
        : banner.waiting ? (banner.forRoblox && !banner.player ? qsTr("Update once Studio closes")
            : qsTr("Update once the game closes"))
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

    visible: banner.status !== ""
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
            // Why the update failed.
            QQC2.ToolTip.visible: detailHover.hovered && banner.forNightcap && banner.nightcap.installFailed
            QQC2.ToolTip.text: banner.nightcap.error
            QQC2.ToolTip.delay: 0

            HoverHandler {
                id: detailHover
            }
        }
        // Flat, not the dock's Play button: Play stays the only accent button in the window.
        PushButton {
            id: button

            objectName: "bannerButton"
            visible: banner.forRoblox || banner.forNightcap
            // Installs where Nightcap can; otherwise opens the Updates card.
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
