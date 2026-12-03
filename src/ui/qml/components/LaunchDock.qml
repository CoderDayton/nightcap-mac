// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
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
    // What the dock reports, most pressing first; every line, the dot and the links follow from it.
    readonly property string status: dock.error !== "" ? "error"
        : dock.launch.starting ? "starting"
        : dock.restart.restarting ? "restarting"
        : dock.running ? "running"
        : !dock.launch.available ? "noGame"
        : !dock.updates.known ? "looking"
        : dock.missing ? "missing"
        : dock.updates.needsNightcap ? (dock.nightcap.newer ? "needsNightcapOut" : "needsNightcap")
        : dock.tooOld ? "tooOld"
        : dock.updates.newer !== "" ? "robloxNew"
        : dock.nightcap.restartNeeded ? "nightcapRestart"
        : dock.nightcap.installing ? "nightcapInstalling"
        : dock.nightcap.error !== "" ? "nightcapFailed"
        : dock.nightcap.newer ? "nightcapNew"
        : "ready"
    // [headline, second line, dot]. The dot: red when you can't play, orange when an update waits, green when
    // all is current.
    readonly property var view: {
        const roblox = dock.updates.newer, have = dock.updates.installedName, latest = dock.nightcap.latest
        switch (dock.status) {
        case "error": return [dock.error, qsTr("Click to dismiss"), "bad"]
        case "starting": return [qsTr("Starting Nightcap…"), "", "busy"]
        case "restarting": return [qsTr("Restarting Nightcap…"), "", "busy"]
        case "running":
            return [dock.restart.pending > 0 ? dock.restart.text : qsTr("Nightcap is running"),
                    dock.tooOld || roblox !== "" ? qsTr("It installs once the game closes") : "", "busy"]
        case "noGame": return [qsTr("Nightcap's game program wasn't found"), "", "bad"]
        case "looking": return [qsTr("Looking for Roblox…"), "", "plain"]
        case "missing": return [qsTr("Roblox isn't installed"), qsTr("Download it to play"), "bad"]
        case "needsNightcapOut":
            return [qsTr("Roblox %1 needs Nightcap %2").arg(roblox).arg(latest),
                    qsTr("Update Nightcap in Settings, then Roblox follows"), "warn"]
        case "needsNightcap":
            return [qsTr("Roblox %1 needs a Nightcap update that isn't out yet").arg(roblox),
                    qsTr("Play still tries the Roblox you have"), "warn"]
        case "tooOld":
            return [qsTr("Roblox %1 is too old to join games").arg(have), qsTr("Download the new one to join games"), "bad"]
        case "robloxNew":
            return [qsTr("Roblox %1 is out").arg(roblox), qsTr("You have %1, which still joins games").arg(have), "warn"]
        case "nightcapRestart": return [qsTr("Nightcap %1 is installed").arg(latest), qsTr("Restart Nightcap to use it"), "warn"]
        case "nightcapInstalling": return [qsTr("Updating Nightcap…"), dock.nightcap.progress, "busy"]
        case "nightcapFailed":
            return [dock.nightcap.newer ? qsTr("Nightcap %1 is out").arg(latest) : qsTr("Ready to play"),
                    qsTr("Nightcap update failed"), dock.nightcap.newer ? "warn" : "good"]
        case "nightcapNew": return [qsTr("Nightcap %1 is out").arg(latest), qsTr("You have %1").arg(dock.nightcap.version), "warn"]
        default:
            return [qsTr("Ready to play"),
                    latest !== "" ? qsTr("Roblox and Nightcap are up to date") : qsTr("Roblox is up to date"), "good"]
        }
    }
    readonly property string headline: dock.view[0]
    readonly property string detail: dock.view[1]
    readonly property string tone: dock.view[2]
    // Hovering the dot or the headline puts both versions on the second line; the links below stay put.
    readonly property bool showVersions: (dotHover.hovered || headlineHover.hovered) && dock.error === ""
    readonly property string versions: dock.missing || !dock.updates.known
        ? qsTr("Nightcap %1").arg(dock.nightcap.version)
        : qsTr("Roblox %1 · Nightcap %2").arg(dock.updates.installedName).arg(dock.nightcap.version)

    // The Update link asks for the Updates card.
    signal openUpdates()

    function toneColor(tone: string): color {
        return tone === "bad" ? Kirigami.Theme.negativeTextColor
            : tone === "warn" ? Kirigami.Theme.neutralTextColor
            : tone === "good" ? Kirigami.Theme.positiveTextColor
            : tone === "busy" ? Kirigami.Theme.highlightColor
            : Qt.alpha(Kirigami.Theme.textColor, Style.dim)
    }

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

            // One dot for both apps, in a soft halo that brightens while the status is hovered.
            Item {
                objectName: "dockDot"
                Layout.alignment: Qt.AlignVCenter
                implicitWidth: Style.px(16)
                implicitHeight: Style.px(16)
                Accessible.role: Accessible.Indicator
                Accessible.name: dock.versions

                Rectangle {
                    anchors.fill: parent
                    radius: width / 2
                    color: dock.toneColor(dock.tone)
                    opacity: dock.tone === "plain" ? 0 : dock.showVersions ? 0.3 : 0.18

                    Behavior on color {
                        ColorAnimation {
                            duration: Style.normal
                        }
                    }
                    Behavior on opacity {
                        NumberAnimation {
                            duration: Style.fast
                        }
                    }
                }
                Rectangle {
                    anchors.centerIn: parent
                    width: Style.px(8)
                    height: width
                    radius: width / 2
                    color: dock.toneColor(dock.tone)

                    Behavior on color {
                        ColorAnimation {
                            duration: Style.normal
                        }
                    }
                }
                HoverHandler {
                    id: dotHover
                }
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

                    HoverHandler {
                        id: headlineHover
                    }
                }
                RowLayout {
                    visible: !dock.narrow && (dock.detail !== "" || downloadNow.visible || updateNightcap.visible
                                              || dock.showVersions)
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    spacing: Style.unit * 2

                    Words {
                        visible: text !== ""
                        text: dock.showVersions ? dock.versions : dock.detail
                        elide: Text.ElideRight
                        maximumLineCount: 1
                        font.pixelSize: Style.textSmall
                        color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
                    }
                    // Hover for why the Nightcap update failed.
                    Rectangle {
                        visible: dock.status === "nightcapFailed" && !dock.showVersions
                        implicitWidth: Style.px(15)
                        implicitHeight: Style.px(15)
                        radius: width / 2
                        color: "transparent"
                        border.width: 1
                        border.color: Qt.alpha(Kirigami.Theme.textColor, whyHover.hovered ? 0.7 : Style.muted)
                        QQC2.ToolTip.visible: whyHover.hovered
                        QQC2.ToolTip.text: dock.nightcap.error
                        QQC2.ToolTip.delay: 0

                        Words {
                            anchors.centerIn: parent
                            text: "?"
                            font.pixelSize: Style.px(10)
                            font.weight: Font.DemiBold
                            color: parent.border.color
                        }
                        HoverHandler {
                            id: whyHover
                        }
                    }
                    LinkButton {
                        id: downloadNow

                        objectName: "downloadNow"
                        visible: ["missing", "tooOld", "robloxNew"].includes(dock.status) && !dock.showVersions
                        enabled: dock.updates.canDownload
                        text: qsTr("Download")
                        onClicked: dock.updates.download()
                    }
                    LinkButton {
                        id: updateNightcap

                        objectName: "updateNightcap"
                        visible: (["needsNightcapOut", "nightcapNew"].includes(dock.status)
                                  || dock.status === "nightcapFailed" && dock.nightcap.newer) && !dock.showVersions
                        text: qsTr("Update")
                        onClicked: dock.openUpdates()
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
