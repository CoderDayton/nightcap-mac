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
        : ""
    readonly property string tone: dock.error !== "" ? "bad"
        : dock.canPlay ? "good"
        : dock.running || dock.launch.starting ? "busy"
        : "plain"

    // Something is happening, so the dock says what instead of showing the versions.
    readonly property bool busy: dock.error !== "" || dock.launch.starting || dock.restart.restarting || dock.running
        || !dock.launch.available
    // Roblox "0.749.0.7491426" reads as "0.749", unless only the build number tells two apart.
    readonly property bool robloxFull: dock.updates.newer !== ""
        && dock.updates.newer.split(".").slice(0, 2).join(".") === dock.updates.installedName.split(".").slice(0, 2).join(".")

    // Nightcap's line asks for the Updates card.
    signal openUpdates()

    function robloxVersion(version: string): string {
        return dock.robloxFull ? version : version.split(".").slice(0, 2).join(".")
    }

    // One app in the stack: a dot with a halo, its name, its version, and a tag that's a button when there's
    // something to do.
    component AppLine: RowLayout {
        id: line

        property string name: ""
        property string version: ""
        // good, new, bad, busy or none.
        property string tone: "none"
        property string tag: ""
        property bool acts: false
        property bool actEnabled: true
        property string tip: ""
        readonly property color ink: line.tone === "good" ? Kirigami.Theme.positiveTextColor
            : line.tone === "bad" ? Kirigami.Theme.negativeTextColor
            : line.tone === "new" || line.tone === "busy" ? Kirigami.Theme.highlightColor
            : Qt.alpha(Kirigami.Theme.textColor, Style.muted)

        signal acted()

        Layout.fillWidth: true
        spacing: Style.unit * 2.5
        Accessible.role: Accessible.StatusBar
        Accessible.name: [line.name, line.version, line.tag].filter(part => part !== "").join(", ")
        Accessible.description: line.tip

        Item {
            Layout.alignment: Qt.AlignVCenter
            implicitWidth: Style.px(14)
            implicitHeight: Style.px(14)

            Rectangle {
                id: halo

                anchors.centerIn: parent
                width: parent.width
                height: width
                radius: width / 2
                color: line.ink
                opacity: 0.2

                SequentialAnimation on scale {
                    running: line.tone === "busy" && line.visible
                    loops: Animation.Infinite
                    onRunningChanged: if (!running) halo.scale = 1

                    NumberAnimation { from: 0.7; to: 1.25; duration: 900; easing.type: Easing.OutQuad }
                    NumberAnimation { to: 0.7; duration: 900; easing.type: Easing.InQuad }
                }
            }
            Rectangle {
                anchors.centerIn: parent
                width: Style.px(7)
                height: width
                radius: width / 2
                color: line.ink
            }
        }
        Words {
            Layout.preferredWidth: nameMetrics.width + Style.unit * 2
            text: line.name
            font.pixelSize: Style.textBody
            font.weight: Font.DemiBold
        }
        // A column of its own, kept when empty, so both tags start at the same place.
        Words {
            Layout.minimumWidth: versionMetrics.width
            text: line.version
            font.pixelSize: Style.textSmall
            font.features: { "tnum": 1 }
            opacity: Style.muted
        }
        // Tinted by the line's tone; filled and clickable when it's an action.
        Rectangle {
            id: chip

            visible: line.tag !== ""
            Layout.alignment: Qt.AlignVCenter
            Layout.maximumWidth: Style.px(260)
            implicitWidth: chipText.implicitWidth + Style.unit * 5
            implicitHeight: Style.px(20)
            radius: height / 2
            color: Qt.alpha(line.ink, !line.acts ? 0.12 : chipHover.hovered && line.actEnabled ? 0.34 : 0.22)
            border.width: line.acts ? 1 : 0
            border.color: Qt.alpha(line.ink, 0.45)
            opacity: line.acts && !line.actEnabled ? Style.dim : 1
            Accessible.role: line.acts ? Accessible.Button : Accessible.StaticText
            Accessible.name: line.tag
            Accessible.onPressAction: if (line.acts && line.actEnabled) line.acted()
            QQC2.ToolTip.visible: chipHover.hovered && line.tip !== ""
            QQC2.ToolTip.text: line.tip
            QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay

            Behavior on color {
                ColorAnimation {
                    duration: Style.fast
                }
            }
            Words {
                id: chipText

                anchors.centerIn: parent
                width: Math.min(implicitWidth, chip.width - Style.unit * 5)
                text: line.acts ? line.tag + "  →" : line.tag
                elide: Text.ElideRight
                font.pixelSize: Style.textSmall
                font.weight: Font.DemiBold
                font.features: { "tnum": 1 }
                color: line.tone === "none" ? Kirigami.Theme.textColor : line.ink
            }
            HoverHandler {
                id: chipHover

                cursorShape: line.acts && line.actEnabled ? Qt.PointingHandCursor : Qt.ArrowCursor
            }
            TapHandler {
                enabled: line.acts && line.actEnabled
                onTapped: line.acted()
            }
        }
        Item {
            Layout.fillWidth: true
        }
    }

    TextMetrics {
        id: nameMetrics

        font.pixelSize: Style.textBody
        font.weight: Font.DemiBold
        text: qsTr("Nightcap")
    }
    TextMetrics {
        id: versionMetrics

        font.pixelSize: Style.textSmall
        font.features: { "tnum": 1 }
        text: "00.000.0"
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
            visible: !dock.downloading && dock.busy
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
        // At rest: Roblox and Nightcap stacked, each with its version and where it stands.
        ColumnLayout {
            objectName: "dockApps"
            visible: !dock.downloading && !dock.busy
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            spacing: Style.unit * 1.5

            AppLine {
                readonly property string installed: dock.updates.installedName
                readonly property string newer: dock.updates.newer

                objectName: "robloxLine"
                name: qsTr("Roblox")
                version: dock.updates.known && !dock.missing ? dock.robloxVersion(installed) : ""
                tone: !dock.updates.known ? "none"
                    : dock.missing ? "new"
                    : dock.tooOld ? "bad"
                    : newer !== "" ? "new"
                    : "good"
                tag: !dock.updates.known ? qsTr("Looking…")
                    : dock.missing ? qsTr("Download")
                    : dock.updates.needsNightcap ? qsTr("%1 needs a newer Nightcap").arg(dock.robloxVersion(newer))
                    : newer !== "" ? qsTr("Get %1").arg(dock.robloxVersion(newer))
                    : qsTr("Up to date")
                acts: dock.updates.known && (dock.missing || newer !== "") && !dock.updates.needsNightcap
                actEnabled: dock.updates.canDownload
                tip: !dock.updates.known ? ""
                    : dock.missing ? qsTr("Roblox isn't installed; Download gets it")
                    : dock.tooOld ? qsTr("Roblox %1 is too old to join games; %2 is out").arg(installed).arg(newer)
                    : newer !== "" ? qsTr("Roblox %1 is out; you have %2, which still joins games").arg(newer).arg(installed)
                    : qsTr("Roblox %1").arg(installed)
                onActed: dock.updates.download()
            }
            AppLine {
                readonly property bool settling: dock.nightcap.installing || dock.nightcap.restartNeeded

                objectName: "nightcapLine"
                name: qsTr("Nightcap")
                version: dock.nightcap.version
                tone: settling ? "busy"
                    : dock.nightcap.newer ? "new"
                    : dock.nightcap.latest !== "" ? "good"
                    : "none"
                tag: dock.nightcap.installing ? (dock.nightcap.percent >= 0
                        ? qsTr("Updating %1%").arg(dock.nightcap.percent) : qsTr("Updating…"))
                    : dock.nightcap.restartNeeded ? qsTr("Restart to finish")
                    : dock.nightcap.newer ? qsTr("Update to %1").arg(dock.nightcap.latest)
                    : dock.nightcap.error !== "" ? qsTr("Couldn't check")
                    : dock.nightcap.latest !== "" ? qsTr("Up to date")
                    : ""
                acts: dock.nightcap.newer && !settling
                tip: dock.nightcap.restartNeeded ? dock.nightcap.message
                    : dock.nightcap.installing ? dock.nightcap.progress
                    : dock.nightcap.error !== "" ? dock.nightcap.error
                    : dock.nightcap.newer ? qsTr("Nightcap %1 is out; Update opens it in Settings").arg(dock.nightcap.latest)
                    : ""
                onActed: dock.openUpdates()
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
