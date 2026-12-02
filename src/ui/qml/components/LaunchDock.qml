// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// Across the bottom of every page: what Nightcap is doing, "Skip launcher", Play in VR and Play
// (Restart while a change waits for one, Join game while a start waits for a Roblox update). Before there's a
// Roblox, Home holds Download and the dock links it.
Rectangle {
    id: dock

    required property Backend backend
    property bool narrow: false
    // Home shows the download's own meter, so the dock keeps only its line.
    property bool home: false
    // How solid the background is, from launcher.window_opacity.
    property real fill: 1
    readonly property UpdatesController updates: dock.backend.updates
    readonly property LaunchController launch: dock.backend.launch
    readonly property RestartController restart: dock.backend.restart
    readonly property NightcapUpdatesController nightcap: dock.backend.nightcapUpdates
    readonly property bool joining: dock.backend.pendingJoin
    readonly property bool tooOld: dock.updates.required && !dock.missing
    readonly property SettingItem skip: dock.backend.config.ready ? dock.backend.config.item("launcher.open_game_directly") : null
    readonly property bool downloading: dock.updates.downloading
    readonly property bool missing: dock.updates.notInstalled
    readonly property bool running: dock.restart.running
    readonly property bool restartable: dock.running && dock.restart.pending > 0 && dock.restart.canRestart
    readonly property bool canPlay: dock.launch.available && !dock.launch.starting && !dock.running && !dock.downloading
        && !dock.missing
    readonly property string error: dock.updates.downloadError !== "" ? dock.updates.downloadError
        : dock.launch.error !== "" ? dock.launch.error
        : dock.restart.error
    readonly property string headline: dock.error !== "" ? dock.error
        : dock.launch.starting ? qsTr("Starting Nightcap…")
        : dock.restart.restarting ? qsTr("Restarting Nightcap…")
        : dock.running ? (dock.restart.pending > 0 ? dock.restart.text : qsTr("Nightcap is running"))
        : !dock.launch.available ? qsTr("Nightcap's game program wasn't found")
        : !dock.updates.known ? qsTr("Looking for Roblox…")
        : dock.missing ? qsTr("Roblox isn't installed")
        : dock.updates.needsNightcap && dock.nightcap.newer
            ? qsTr("Roblox %1 needs Nightcap %2").arg(dock.updates.newer).arg(dock.nightcap.latest)
        : dock.updates.needsNightcap ? qsTr("Roblox %1 needs a Nightcap update that isn't out yet").arg(dock.updates.newer)
        : dock.tooOld ? qsTr("Roblox %1 is too old to join games").arg(dock.updates.installedName)
        : dock.updates.newer !== "" ? qsTr("Roblox %1 is out").arg(dock.updates.newer)
        : qsTr("Ready to play")
    readonly property string detail: dock.error !== "" ? qsTr("Click to dismiss")
        : dock.running && (dock.tooOld || dock.updates.newer !== "") ? qsTr("It installs once the game closes")
        : dock.running ? ""
        : dock.missing ? qsTr("Download it to play")
        : dock.updates.needsNightcap && dock.nightcap.newer ? qsTr("Update Nightcap in Settings, then Roblox follows")
        : dock.updates.needsNightcap ? qsTr("Play still tries the Roblox you have")
        : dock.tooOld ? qsTr("Download the new one to join games")
        : dock.updates.newer !== "" ? qsTr("The one you have still joins games")
        : dock.canPlay ? qsTr("Roblox is up to date")
        : ""
    readonly property string tone: dock.error !== "" ? "bad"
        : dock.canPlay ? "good"
        : dock.running || dock.launch.starting ? "busy"
        : "plain"

    function dismiss() {
        dock.updates.dismissDownloadError()
        dock.launch.dismissError()
        dock.restart.dismissError()
    }

    implicitHeight: Style.px(68)
    color: Qt.alpha(Qt.tint(Kirigami.Theme.backgroundColor, Qt.alpha(Kirigami.Theme.textColor, 0.045)), dock.fill)
    Accessible.role: Accessible.ToolBar
    Accessible.name: qsTr("Play")

    Rectangle {
        width: parent.width
        height: 1
        color: Qt.alpha(Kirigami.Theme.textColor, 0.1)
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: Style.unit * 5
        anchors.rightMargin: Style.unit * 4
        spacing: Style.unit * 4

        RowLayout {
            objectName: "dockStatus"
            visible: !dock.downloading
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            spacing: Style.unit * 2.5

            Rectangle {
                Layout.alignment: Qt.AlignVCenter
                implicitWidth: Style.px(8)
                implicitHeight: Style.px(8)
                radius: width / 2
                color: dock.tone === "bad" ? Kirigami.Theme.negativeTextColor
                    : dock.tone === "good" ? Kirigami.Theme.positiveTextColor
                    : dock.tone === "busy" ? Kirigami.Theme.highlightColor
                    : Qt.alpha(Kirigami.Theme.textColor, Style.dim)
            }
            ColumnLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                spacing: 1

                Words {
                    objectName: "dockHeadline"
                    Layout.fillWidth: true
                    text: dock.headline
                    elide: Text.ElideRight
                    maximumLineCount: 1
                    font.pixelSize: Style.textBody
                    font.weight: Font.DemiBold
                    color: dock.error !== "" ? Kirigami.Theme.negativeTextColor : Kirigami.Theme.textColor
                    Accessible.role: Accessible.StatusBar
                    Accessible.name: dock.headline
                }
                RowLayout {
                    visible: !dock.narrow && (dock.detail !== "" || downloadNow.visible)
                    spacing: Style.unit * 2

                    Words {
                        visible: dock.detail !== ""
                        text: dock.detail
                        elide: Text.ElideRight
                        maximumLineCount: 1
                        font.pixelSize: Style.textSmall
                        color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
                    }
                    LinkButton {
                        id: downloadNow

                        objectName: "downloadNow"
                        visible: dock.error === "" && (dock.updates.newer !== "" || dock.missing) && !dock.running
                            && !dock.updates.needsNightcap
                        enabled: dock.updates.canDownload
                        text: qsTr("Download")
                        onClicked: dock.updates.download()
                    }
                }
            }

            TapHandler {
                enabled: dock.error !== ""
                onTapped: dock.dismiss()
            }
        }
        ColumnLayout {
            objectName: "dockProgress"
            visible: dock.downloading
            Layout.fillWidth: true
            Layout.maximumWidth: dock.narrow ? Style.px(220) : Style.px(360)
            spacing: Style.unit * 1.5

            Words {
                Layout.fillWidth: true
                text: dock.joining
                    ? (dock.updates.percent >= 0 ? qsTr("Updating Roblox, then joining… %1%").arg(dock.updates.percent)
                        : qsTr("Updating Roblox, then joining…"))
                    : dock.updates.percent >= 0 ? qsTr("Downloading Roblox… %1%").arg(dock.updates.percent)
                    : qsTr("Downloading Roblox…")
                elide: Text.ElideRight
                font.pixelSize: Style.textBody
                font.weight: Font.DemiBold
            }
            Meter {
                objectName: "dockMeter"
                visible: !dock.home
                Layout.fillWidth: true
                percent: dock.updates.percent
                name: qsTr("Roblox download")
            }
            Words {
                visible: !dock.home && !dock.narrow && dock.updates.progress !== ""
                Layout.fillWidth: true
                text: dock.updates.progress
                elide: Text.ElideRight
                maximumLineCount: 1
                font.pixelSize: Style.textSmall
                color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
            }
        }
        Item {
            visible: dock.downloading
            Layout.fillWidth: true
        }

        RowLayout {
            objectName: "skipLauncher"
            visible: dock.skip !== null
            spacing: Style.unit * 2.5

            Toggle {
                on: dock.skip !== null && dock.skip.value === true
                name: qsTr("Skip launcher")
                detail: qsTr("The app menu entry starts Roblox without this window")
                onFlipped: on => dock.skip.set(on)
            }
            Text {
                text: qsTr("Skip launcher")
                font.pixelSize: Style.textBody
                color: Kirigami.Theme.textColor

                TapHandler {
                    onTapped: dock.skip.set(!(dock.skip.value === true))
                }
            }
        }
        Rectangle {
            implicitWidth: 1
            implicitHeight: Style.px(30)
            color: Qt.alpha(Kirigami.Theme.textColor, 0.12)
        }
        DockButton {
            id: playVr

            objectName: "playVr"
            glyph: "headset"
            text: dock.narrow ? "" : qsTr("Play in VR")
            tip: qsTr("Starts Roblox in your headset this time")
            enabled: dock.canPlay
            blocked: dock.launch.vrReady ? "" : dock.launch.vrMissing.charAt(0).toUpperCase() + dock.launch.vrMissing.slice(1)
            onClicked: if (playVr.live) dock.launch.play(true)
        }
        DockButton {
            objectName: "play"
            Layout.preferredWidth: dock.restartable ? -1 : Style.px(dock.narrow ? 96 : 150)
            primary: true
            glyph: dock.restartable ? "reset" : "play"
            text: dock.restartable ? qsTr("Restart") : dock.joining ? qsTr("Join game") : qsTr("Play")
            tip: dock.restartable ? qsTr("Closes the game and starts it again with the new settings")
                : dock.joining ? qsTr("Joins now with the Roblox you have") : ""
            blocked: dock.missing && !dock.restartable ? qsTr("Download Roblox first") : ""
            enabled: dock.restartable || dock.canPlay
            onClicked: {
                if (dock.restartable)
                    dock.restart.restart()
                else if (dock.canPlay && dock.joining)
                    dock.backend.joinNow()
                else if (dock.canPlay)
                    dock.launch.play(false)
            }
        }
    }
}
