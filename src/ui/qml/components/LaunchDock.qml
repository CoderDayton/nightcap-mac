// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

// Across the bottom of every page: the app switch (which app, and how it stands), "Skip launcher"
// and Play (Restart while a change waits for one, Join game while a start waits for a Roblox update), or Launch on
// the Studio side. Before there's a Roblox, Home holds Download and the dock links it.
Rectangle {
    id: dock

    required property Backend backend
    // "player" or "studio".
    property string side: "player"
    readonly property bool player: dock.side === "player"
    readonly property StudioController studio: dock.backend.studio
    readonly property UpdatesController studioUpdates: dock.studio.updates
    readonly property UpdatesController shownUpdates: dock.player ? dock.updates : dock.studioUpdates
    readonly property SettingItem autoUpdate: dock.backend.config.ready ? dock.backend.config.item("updates.automatic") : null
    property bool narrow: false
    // The open sidebar's width, which the app switch lines up with.
    property real sideWidth: Style.px(248)
    // Home shows the download's own meter, so the dock keeps only its line.
    property bool home: false
    // How solid the background is, from launcher.window_opacity.
    property real fill: 1
    readonly property UpdatesController updates: dock.backend.updates
    readonly property LaunchController launch: dock.backend.launch
    readonly property RestartController restart: dock.backend.restart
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
    // What the dock reports, most pressing first; every line, the dot and the links follow from it. Nightcap's own
    // updates show in the banner.
    readonly property string status: dock.error !== "" ? "error"
        : dock.downloading ? "downloading"
        : dock.launch.starting ? "starting"
        : dock.restart.restarting ? "restarting"
        : dock.running ? "running"
        : !dock.launch.available ? "noGame"
        : !dock.updates.known ? "looking"
        : dock.missing ? "missing"
        : dock.tooOld ? "tooOld"
        : dock.updates.newer !== "" ? "robloxNew"
        : "ready"
    // [headline, second line, dot]. The dot: red when you can't play, orange when an update waits, green when
    // all is current.
    readonly property var view: {
        const roblox = dock.updates.newer, have = dock.updates.installedName
        switch (dock.status) {
        case "error": return [dock.error, "", "bad"]
        case "downloading": return [dock.progressText, dock.updates.progress, "busy"]
        case "starting": return [qsTr("Starting Nightcap…"), "", "busy"]
        case "restarting": return [qsTr("Restarting Nightcap…"), "", "busy"]
        case "running":
            return [dock.restart.pending > 0 ? dock.restart.text : qsTr("Nightcap is running"),
                    dock.tooOld || roblox !== "" && !dock.updates.waits
                        ? qsTr("It installs once the game closes") : "",
                    "busy"]
        case "noGame": return [qsTr("Nightcap's game program wasn't found"), "", "bad"]
        case "looking": return [qsTr("Looking for Roblox…"), "", "plain"]
        case "missing": return [qsTr("Roblox isn't installed"), qsTr("Download it to play"), "bad"]
        case "tooOld":
            return [qsTr("Roblox %1 is too old to join games").arg(have), qsTr("Download the new one to join games"), "bad"]
        case "robloxNew":
            return [qsTr("Roblox %1 is out").arg(roblox), qsTr("You have %1, which still joins games").arg(have), "warn"]
        default: return [qsTr("Ready"), dock.versions, "good"]
        }
    }
    readonly property string progressText: dock.joining
        ? (dock.updates.percent >= 0 ? qsTr("Updating Roblox, then joining… %1%").arg(dock.updates.percent)
            : qsTr("Updating Roblox, then joining…"))
        : dock.updates.percent >= 0 ? qsTr("Downloading Roblox… %1%").arg(dock.updates.percent)
        : qsTr("Downloading Roblox…")
    readonly property string studioError: dock.studioUpdates.downloadError !== "" ? dock.studioUpdates.downloadError
        : dock.studio.launchError
    readonly property bool studioMissing: dock.studio.known && dock.studio.installed === ""
    readonly property bool canLaunch: dock.studio.installed !== "" && !dock.studio.starting && !dock.studio.running
        && !dock.studioUpdates.downloading
    readonly property string studioVersion: dock.studio.installed === "" ? ""
        : qsTr("Studio %1").arg(dock.short(dock.studio.installed))
    // What Studio reports, as `status` does for the game.
    readonly property string studioStatus: dock.studioError !== "" ? "error"
        : dock.studioUpdates.downloading ? "downloading"
        : dock.studio.starting ? "starting"
        : dock.studio.running ? "running"
        : !dock.studio.known ? "looking"
        : dock.studioMissing ? "missing"
        : dock.studioUpdates.required ? "damaged"
        : dock.studioUpdates.newer !== "" ? "studioNew"
        : "ready"
    // Studio's [headline, second line, dot], as `view` is the game's.
    readonly property var studioView: {
        const updates = dock.studioUpdates
        switch (dock.studioStatus) {
        case "error": return [dock.studioError, "", "bad"]
        case "downloading":
            return [updates.percent >= 0 ? qsTr("Downloading Studio… %1%").arg(updates.percent)
                : qsTr("Downloading Studio…"), updates.progress, "busy"]
        case "starting": return [qsTr("Starting Roblox Studio…"), "", "busy"]
        case "running":
            return [qsTr("Running"), updates.newer !== "" && !updates.waits && dock.autoUpdate?.value === true
                ? qsTr("%1 installs once Studio closes").arg(updates.newer) : dock.studioVersion, "busy"]
        case "looking": return [qsTr("Looking for Roblox Studio…"), "", "plain"]
        case "missing": return [qsTr("Not installed"), "", "plain"]
        // Recorded as installed, but its files don't check out.
        case "damaged": return [qsTr("Studio's files are damaged"), qsTr("Download it again"), "bad"]
        case "studioNew":
            // The version last: a narrow dock cuts the end off.
            return [qsTr("New Studio is out"), qsTr("%1, you have %2").arg(updates.newer).arg(dock.studio.installed), "warn"]
        default: return [qsTr("Ready"), dock.studioVersion, "good"]
        }
    }
    readonly property var shown: dock.player ? dock.view : dock.studioView
    readonly property string tone: dock.shown[2]
    readonly property bool failed: dock.player ? dock.error !== "" : dock.studioError !== ""
    // Home and the sidebar carry Nightcap's version.
    readonly property string versions: dock.missing || !dock.updates.known ? ""
        : qsTr("Roblox %1").arg(dock.short(dock.updates.installedName))

    signal sideRequested(string side)

    // 0.751.0.7511598 as 0.751; Home has the full one.
    function short(version: string): string {
        return version.split(".").slice(0, 2).join(".")
    }

    // The switch and its menu sum a view up in one line.
    function line(view: var): string {
        return view[1] !== "" ? view[0] + " · " + view[1] : view[0]
    }

    function toneColor(tone: string): color {
        return tone === "bad" ? Kirigami.Theme.negativeTextColor
            : tone === "warn" ? Kirigami.Theme.neutralTextColor
            : tone === "good" ? Kirigami.Theme.positiveTextColor
            : tone === "busy" ? Kirigami.Theme.highlightColor
            : Qt.alpha(Kirigami.Theme.textColor, Style.dim)
    }

    function dismiss() {
        if (!dock.player) {
            dock.studio.dismissErrors()
            return
        }
        dock.updates.dismissDownloadError()
        dock.launch.dismissError()
        dock.restart.dismissError()
    }

    implicitHeight: Style.px(68)
    color: Qt.alpha(Qt.tint(Kirigami.Theme.backgroundColor, Qt.alpha(Kirigami.Theme.textColor, 0.045)), dock.fill)
    Accessible.role: Accessible.ToolBar
    Accessible.name: qsTr("Play")

    // A status dot in a soft halo.
    component Dot: Item {
        id: dot

        property string tone: "plain"
        property real size: Style.px(16)

        implicitWidth: dot.size
        implicitHeight: dot.size

        Rectangle {
            anchors.fill: parent
            radius: width / 2
            color: dock.toneColor(dot.tone)
            opacity: dot.tone === "plain" ? 0 : 0.18

            Behavior on color {
                ColorAnimation {
                    duration: Style.normal
                }
            }
        }
        Rectangle {
            anchors.centerIn: parent
            width: Math.round(dot.size / 2)
            height: width
            radius: width / 2
            color: dock.toneColor(dot.tone)

            Behavior on color {
                ColorAnimation {
                    duration: Style.normal
                }
            }
        }
    }

    Rectangle {
        width: parent.width
        height: 1
        color: Qt.alpha(Kirigami.Theme.textColor, 0.1)
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: Style.unit * 3
        anchors.rightMargin: Style.unit * 4
        spacing: Style.unit * 3

        // Which app the dock is for, and how it stands; opens the menu that switches app.
        T.Button {
            id: appSwitch

            objectName: "appSwitch"
            // As wide as the open sidebar, shrinking only when the row runs out of room. The status elides here
            // and reads in full in the menu.
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.maximumWidth: dock.sideWidth - Style.unit * 6.5 - 1
            implicitWidth: Layout.maximumWidth
            implicitHeight: Style.px(54)
            leftPadding: Style.unit * 4
            rightPadding: Style.unit * 4
            hoverEnabled: true
            Accessible.name: qsTr("%1: %2. Switch app").arg(appName.text).arg(statusLine.text)
            onClicked: menu.opened ? menu.close() : menu.open()

            contentItem: RowLayout {
                id: switchRow

                spacing: Style.unit * 3

                AppTile {
                    objectName: "dockTile"
                    Layout.alignment: Qt.AlignVCenter
                    side: dock.side
                    size: Style.px(36)

                    // How the app stands, on the tile's corner, ringed to lift it off the drawing.
                    Rectangle {
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        anchors.rightMargin: -Style.unit * 1.5
                        anchors.bottomMargin: -Style.unit * 1.5
                        width: Style.px(16)
                        height: width
                        radius: width / 2
                        color: Kirigami.Theme.backgroundColor

                        Dot {
                            objectName: "dockDot"
                            anchors.centerIn: parent
                            size: Style.px(12)
                            tone: dock.tone
                            Accessible.role: Accessible.Indicator
                            Accessible.name: dock.line(dock.shown)
                        }
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    spacing: 1

                    Words {
                        id: appName

                        objectName: "dockApp"
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: dock.player ? "Roblox" : "Roblox Studio"
                        elide: Text.ElideRight
                        maximumLineCount: 1
                        font.pixelSize: Style.textBody
                        font.weight: Font.DemiBold
                    }
                    Words {
                        id: statusLine

                        objectName: "dockHeadline"
                        // Narrow, the line stays only for what needs you.
                        visible: !dock.narrow || dock.tone !== "good"
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        // Pending restarts read in the menu.
                        text: dock.player && dock.status === "running" ? qsTr("Nightcap is running") : dock.line(dock.shown)
                        elide: Text.ElideRight
                        maximumLineCount: 1
                        font.pixelSize: Style.textSmall
                        color: dock.failed ? Kirigami.Theme.negativeTextColor : Qt.alpha(Kirigami.Theme.textColor, Style.muted)
                        Accessible.role: Accessible.StatusBar
                        Accessible.name: statusLine.text
                    }
                }
                Glyph {
                    Layout.alignment: Qt.AlignVCenter
                    Layout.leftMargin: Style.unit
                    name: "chevron"
                    size: 14
                    rotation: menu.opened ? 0 : 180
                    color: Qt.alpha(Kirigami.Theme.textColor, appSwitch.hovered || menu.opened ? 0.95 : Style.muted)
                }
            }

            background: Rectangle {
                radius: Style.radius + 2
                color: Qt.alpha(Kirigami.Theme.textColor, appSwitch.down ? Style.tint
                    : appSwitch.hovered || menu.opened ? Style.hover : Style.fill)
                border.width: appSwitch.visualFocus ? 2 : 1
                border.color: appSwitch.visualFocus || menu.opened ? Kirigami.Theme.highlightColor
                    : Qt.alpha(Kirigami.Theme.textColor, Style.hairline)

                Behavior on color {
                    ColorAnimation {
                        duration: Style.fast
                    }
                }
            }

            HoverHandler {
                cursorShape: Qt.PointingHandCursor
            }
        }

        RowLayout {
            spacing: Style.unit * 2

            LinkButton {
                objectName: "downloadNow"
                visible: dock.player ? ["missing", "tooOld", "robloxNew"].includes(dock.status)
                    : ["damaged", "studioNew"].includes(dock.studioStatus)
                enabled: dock.shownUpdates.canDownload
                text: qsTr("Download")
                onClicked: dock.shownUpdates.download()
            }
            LinkButton {
                objectName: "dismissError"
                visible: dock.failed
                text: qsTr("Dismiss")
                onClicked: dock.dismiss()
            }
        }

        // The download's meter, where Home doesn't show its own.
        Meter {
            objectName: "dockMeter"
            visible: dock.shownUpdates.downloading && !dock.home
            Layout.fillWidth: true
            Layout.maximumWidth: dock.narrow ? Style.px(120) : Style.px(240)
            percent: dock.shownUpdates.percent
            name: dock.player ? qsTr("Roblox download") : qsTr("Roblox Studio download")
        }
        Item {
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
            visible: dock.skip !== null
            implicitWidth: 1
            implicitHeight: Style.px(30)
            color: Qt.alpha(Kirigami.Theme.textColor, 0.12)
        }
        DockButton {
            objectName: "play"
            visible: dock.player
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
                    dock.launch.play()
            }
        }
        DockButton {
            objectName: "launchStudio"
            visible: !dock.player
            Layout.preferredWidth: Style.px(dock.narrow ? 96 : 150)
            primary: true
            glyph: "play"
            text: qsTr("Launch")
            blocked: dock.studioMissing ? qsTr("Install Roblox Studio first") : ""
            enabled: dock.canLaunch
            onClicked: dock.studio.launch()
        }
    }

    // Both apps and how each stands; a pick switches the dock, Home and the sidebar to it.
    QQC2.Popup {
        id: menu

        objectName: "appMenu"
        // On the switch, so a press on it toggles the menu rather than closing and reopening it.
        parent: appSwitch
        x: 0
        y: -menu.height - Style.unit * 2 - appSwitch.y
        width: Math.min(Style.px(320), dock.width - Style.unit * 6)
        padding: Style.unit * 2
        topPadding: Style.unit * 3
        modal: false
        focus: true
        closePolicy: QQC2.Popup.CloseOnEscape | QQC2.Popup.CloseOnPressOutsideParent

        background: Rectangle {
            radius: Style.radius + 4
            color: Qt.tint(Kirigami.Theme.backgroundColor, Qt.alpha(Kirigami.Theme.textColor, 0.07))
            border.width: 1
            border.color: Qt.alpha(Kirigami.Theme.textColor, 0.12)
        }

        enter: Transition {
            NumberAnimation {
                property: "opacity"
                from: 0
                to: 1
                duration: Style.fast
            }
        }
        exit: Transition {
            NumberAnimation {
                property: "opacity"
                from: 1
                to: 0
                duration: Style.fast
            }
        }

        contentItem: ColumnLayout {
            spacing: Style.unit

            Words {
                Layout.leftMargin: Style.unit * 2
                Layout.bottomMargin: Style.unit
                text: qsTr("Switch app")
                font.pixelSize: Style.textSmall
                font.weight: Font.DemiBold
                color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
                Accessible.role: Accessible.Heading
            }
            Repeater {
                model: [
                    {id: "player", name: "Roblox", view: dock.view},
                    {id: "studio", name: "Roblox Studio", view: dock.studioView}
                ]

                T.Button {
                    id: app

                    required property var modelData
                    readonly property bool here: dock.side === app.modelData.id
                    readonly property bool installable: app.modelData.id === "studio" && dock.studioMissing
                        && !dock.studioUpdates.downloading

                    objectName: app.modelData.id === "player" ? "pickPlayer" : "pickStudio"
                    Layout.fillWidth: true
                    implicitHeight: Style.px(58)
                    leftPadding: Style.unit * 2
                    rightPadding: Style.unit * 3
                    hoverEnabled: true
                    Accessible.name: app.modelData.name
                    Accessible.description: dock.line(app.modelData.view)
                    onClicked: {
                        dock.sideRequested(app.modelData.id)
                        menu.close()
                    }

                    contentItem: RowLayout {
                        spacing: Style.unit * 3

                        AppTile {
                            objectName: "pickTile"
                            Layout.preferredWidth: size
                            Layout.preferredHeight: size
                            side: app.modelData.id
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            spacing: 2

                            Words {
                                Layout.fillWidth: true
                                text: app.modelData.name
                                elide: Text.ElideRight
                                font.pixelSize: Style.textHeading
                                font.weight: Font.DemiBold
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                spacing: Style.unit * 2

                                Dot {
                                    size: Style.px(10)
                                    tone: app.modelData.view[2]
                                }
                                Words {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    text: dock.line(app.modelData.view)
                                    elide: Text.ElideRight
                                    maximumLineCount: 1
                                    font.pixelSize: Style.textSmall
                                    color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
                                }
                            }
                        }
                        Item {
                            Layout.leftMargin: Style.unit * 3
                            Layout.preferredWidth: installLink.visible ? installLink.implicitWidth : Style.px(16)
                            Layout.fillHeight: true

                            Glyph {
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                visible: app.here
                                name: "check"
                                size: 16
                                color: Style.accentInk
                            }
                            LinkButton {
                                id: installLink

                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                visible: app.installable && !app.here
                                enabled: dock.studioUpdates.canDownload
                                text: qsTr("Install")
                                onClicked: {
                                    dock.studioUpdates.download()
                                    dock.sideRequested("studio")
                                    menu.close()
                                }
                            }
                        }
                    }

                    background: Rectangle {
                        radius: Style.radius + 2
                        color: Qt.alpha(Kirigami.Theme.textColor, app.down ? Style.tint
                            : app.hovered ? Style.hover : app.here ? Style.fill : 0)
                        border.width: app.visualFocus ? 2 : 0
                        border.color: Kirigami.Theme.highlightColor
                    }

                    HoverHandler {
                        cursorShape: Qt.PointingHandCursor
                    }
                }
            }
            Rectangle {
                Layout.fillWidth: true
                Layout.topMargin: Style.unit
                Layout.bottomMargin: Style.unit
                implicitHeight: 1
                color: Qt.alpha(Kirigami.Theme.textColor, 0.1)
            }
            RowLayout {
                Layout.leftMargin: Style.unit * 2
                Layout.rightMargin: Style.unit * 2
                Layout.bottomMargin: Style.unit
                spacing: Style.unit * 2

                Keycap {
                    text: qsTr("Ctrl 1")
                }
                Words {
                    text: "Roblox"
                    font.pixelSize: Style.textSmall
                    color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
                }
                Item {
                    Layout.fillWidth: true
                }
                Keycap {
                    text: qsTr("Ctrl 2")
                }
                Words {
                    text: "Roblox Studio"
                    font.pixelSize: Style.textSmall
                    color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
                }
            }
        }
    }
}
