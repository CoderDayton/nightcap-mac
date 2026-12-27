// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// The launcher's front page: icon, versions, the download while one runs, and the last three servers Rejoin can reach.
// The Studio side has the last three things Studio opened instead, and Install until Studio is in.
Flickable {
    id: home

    required property Backend backend
    // "player" or "studio"; the page fades in again when it changes.
    property string side: "player"
    readonly property bool player: home.side === "player"
    readonly property StudioController studio: home.backend.studio
    readonly property bool studioMissing: home.studio.known && home.studio.installed === ""
    readonly property RecordList servers: home.backend.servers.recent
    // Room left at the top for a title bar drawn over the page.
    property real topInset: 0
    readonly property bool roomy: home.height - home.topInset > Style.px(600)
    // First launch: nothing to rejoin until Roblox is in, so the download takes the middle.
    readonly property bool firstRun: home.backend.updates.notInstalled || home.backend.updates.downloading
    signal allServersRequested
    signal allExperiencesRequested

    readonly property ExperiencesController experiences: home.backend.experiences
    // True while the Studio side's list is on screen; what Studio opened is read again each time.
    readonly property bool showsStudio: home.visible && !home.player && !home.studioMissing
    readonly property bool windowActive: home.Window.active

    function readStudio() {
        if (home.showsStudio)
            home.experiences.refresh()
    }

    onShowsStudioChanged: home.readStudio()
    onWindowActiveChanged: {
        if (home.windowActive)
            home.readStudio()
    }
    Component.onCompleted: home.readStudio()
    onSideChanged: sideFade.restart()

    // Centred while it fits; scrolls from the top in a short window.
    contentWidth: width
    contentHeight: Math.max(home.height, home.topInset + column.implicitHeight + Style.page * 2)
    interactive: home.contentHeight > home.height
    boundsBehavior: Flickable.StopAtBounds
    clip: true
    QQC2.ScrollBar.vertical: Scroller {}

    ColumnLayout {
        id: column

        x: (home.width - width) / 2
        y: home.topInset + (home.contentHeight - home.topInset - column.implicitHeight) / 2
        width: Math.min(home.width - Style.unit * 12, Style.px(520))
        spacing: Style.unit * 2

        NumberAnimation {
            id: sideFade

            target: column
            property: "opacity"
            from: 0
            to: 1
            duration: Style.normal
            easing.type: Easing.OutCubic
        }

        Image {
            id: logo

            objectName: "logo"
            Layout.alignment: Qt.AlignHCenter
            source: home.backend.appIcon.source
            sourceSize: Qt.size(Style.px(home.roomy ? 120 : 84), Style.px(home.roomy ? 120 : 84))
            smooth: true
            Accessible.ignored: true
        }
        Text {
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: Style.unit * 2
            text: home.player ? "Nightcap" : "Nightcap Studio"
            font.pixelSize: Style.px(30)
            font.weight: Font.Bold
            color: Kirigami.Theme.textColor
            Accessible.role: Accessible.Heading
        }
        Text {
            objectName: "versions"
            Layout.alignment: Qt.AlignHCenter
            text: !home.player ? (home.studio.installed !== ""
                    ? qsTr("Studio %1  ·  %2").arg(home.studio.installed).arg(home.backend.app.version)
                    : home.backend.app.version)
                : home.backend.updates.installedName !== ""
                ? qsTr("Roblox %1  ·  %2").arg(home.backend.updates.installedName).arg(home.backend.app.version)
                : home.backend.app.version
            font.pixelSize: Style.textBody
            color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
        }

        ColumnLayout {
            objectName: "studioInstalling"
            visible: !home.player && home.studio.updates.downloading
            Layout.fillWidth: true
            Layout.topMargin: Style.unit * (home.roomy ? 6 : 3)
            spacing: Style.unit * 1.5

            Meter {
                Layout.fillWidth: true
                percent: home.studio.updates.percent
                name: qsTr("Roblox Studio download")
            }
            Words {
                Layout.alignment: Qt.AlignHCenter
                text: home.studio.updates.progress
                font.pixelSize: Style.textSmall
                color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
            }
        }
        DockButton {
            objectName: "installStudio"
            visible: !home.player && home.studioMissing && !home.studio.updates.downloading
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: Style.unit * (home.roomy ? 6 : 3)
            Layout.preferredWidth: Style.px(220)
            implicitHeight: Style.px(48)
            primary: true
            glyph: "download"
            text: qsTr("Install Studio")
            enabled: home.studio.updates.canDownload
            onClicked: home.studio.updates.download()
        }
        Words {
            visible: !home.player && home.studioMissing && !home.studio.updates.downloading
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: Style.unit * (home.roomy ? 6 : 3)
            text: qsTr("Nightcap downloads Roblox Studio for Mac from Roblox")
            font.pixelSize: Style.textSmall
            color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
        }

        ColumnLayout {
            visible: home.player && home.backend.updates.downloading
            Layout.fillWidth: true
            Layout.topMargin: Style.unit * (home.roomy ? 6 : 3)
            spacing: Style.unit * 1.5

            Meter {
                Layout.fillWidth: true
                percent: home.backend.updates.percent
                name: qsTr("Roblox download")
            }
            Words {
                Layout.alignment: Qt.AlignHCenter
                text: home.backend.updates.progress
                font.pixelSize: Style.textSmall
                color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
            }
        }

        DockButton {
            objectName: "downloadRoblox"
            visible: home.player && home.backend.updates.notInstalled && !home.backend.updates.downloading
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: Style.unit * (home.roomy ? 6 : 3)
            Layout.preferredWidth: Style.px(220)
            implicitHeight: Style.px(48)
            primary: true
            glyph: "download"
            text: qsTr("Download Roblox")
            enabled: home.backend.updates.canDownload && !home.backend.restart.running
            onClicked: home.backend.updates.download()
        }
        Words {
            visible: home.player && home.backend.updates.notInstalled && !home.backend.updates.downloading
            Layout.alignment: Qt.AlignHCenter
            // As far below the button as the button is below the versions, so it sits centred between them.
            Layout.topMargin: Style.unit * (home.roomy ? 6 : 3)
            text: home.backend.updates.downloadSize !== ""
                ? qsTr("Nightcap downloads Roblox's Mac client (%1) from Roblox").arg(home.backend.updates.downloadSize)
                : qsTr("Nightcap downloads Roblox's Mac client from Roblox")
            font.pixelSize: Style.textSmall
            color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
        }

        RowLayout {
            visible: home.player && !home.firstRun && home.servers.count > 0
            Layout.fillWidth: true
            Layout.topMargin: Style.unit * (home.roomy ? 8 : 4)

            Words {
                Layout.fillWidth: true
                text: qsTr("Jump back in")
                font.pixelSize: Style.textSmall
                font.weight: Font.DemiBold
                color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
                Accessible.role: Accessible.Heading
            }
            LinkButton {
                objectName: "allServers"
                // Its padding hangs past the edge, so the words end where the cards do.
                Layout.rightMargin: -Style.unit
                visible: home.backend.servers.list.count > home.servers.count
                text: qsTr("All servers")
                onClicked: home.allServersRequested()
            }
        }
        Repeater {
            model: home.servers

            ServerRow {
                id: recent

                required property int row
                required name
                required played
                required publicServer
                required rejoinable
                required thumbnail
                required thumbnailLoading
                required region
                required playTime

                visible: home.player && !home.firstRun
                playedWord: false
                Layout.fillWidth: true
                busy: !home.backend.launch.available || home.backend.launch.starting || home.backend.updates.downloading
                    || home.backend.updates.notInstalled || home.backend.servers.joining
                onRejoined: home.backend.servers.rejoin(recent.row)
            }
        }

        RowLayout {
            objectName: "studioJumpBack"
            visible: !home.player && !home.studioMissing && home.experiences.recent.count > 0
            Layout.fillWidth: true
            Layout.topMargin: Style.unit * (home.roomy ? 8 : 4)

            Words {
                Layout.fillWidth: true
                text: qsTr("Jump back in")
                font.pixelSize: Style.textSmall
                font.weight: Font.DemiBold
                color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
                Accessible.role: Accessible.Heading
            }
            LinkButton {
                objectName: "allExperiences"
                text: qsTr("All experiences")
                onClicked: home.allExperiencesRequested()
            }
        }
        Repeater {
            model: home.experiences.recent

            ServerRow {
                id: opened

                required property string key
                required property string detail
                required property string note
                required property bool openable
                required property bool published
                required name
                required thumbnail
                required thumbnailLoading

                objectName: "recentExperience"
                visible: !home.player && !home.studioMissing
                Layout.fillWidth: true
                art: true
                action: qsTr("Launch")
                played: opened.detail
                region: opened.note
                // A running Studio takes a place file, not a published place.
                busy: !opened.openable || home.studio.starting || home.studio.updates.downloading
                    || (opened.published && home.studio.running)
                onRejoined: home.experiences.open(opened.key)
            }
        }
    }
}
