// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// Every past server kept, newest first, with whether it still runs.
Flickable {
    id: page

    required property Backend backend
    readonly property ServersController servers: page.backend.servers
    readonly property int gutter: Math.max(Style.page, (page.width - Style.content) / 2)
    readonly property int pageSize: 10
    readonly property int pageCount: Math.max(1, Math.ceil(page.servers.list.count / page.pageSize))
    // Removing the last server of the last page steps back one.
    readonly property int shown: Math.min(page.wanted, page.pageCount - 1)
    readonly property int first: page.shown * page.pageSize
    property int wanted: 0

    function turn(by: int) {
        page.wanted = page.shown + by
        page.contentY = 0
    }

    contentWidth: width
    contentHeight: column.implicitHeight + Style.page * 2
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    QQC2.ScrollBar.vertical: Scroller {}

    ColumnLayout {
        id: column

        x: page.gutter
        y: Style.page
        width: page.width - page.gutter * 2
        spacing: Style.unit * 3

        RowLayout {
            Layout.fillWidth: true
            Layout.bottomMargin: Style.unit * 2
            spacing: Style.unit * 3

            PageHeader {
                Layout.fillWidth: true
                glyph: "servers"
                title: qsTr("Servers")
                subtitle: qsTr("Where you played, and a way back in")
            }
            QQC2.BusyIndicator {
                Layout.preferredWidth: 18
                Layout.preferredHeight: 18
                visible: page.servers.checking
                running: page.servers.checking
            }
            PushButton {
                objectName: "serversHelp"
                quiet: true
                glyph: "info"
                tip: qsTr("Rejoin gets you back into the same server, the way you joined it before. A public server is checked first, with your sign-in, and if it has shut down you join another one. Paste a roblox.com link to join any game. A server's city shows when Server location is on.")
                Accessible.name: qsTr("About Servers")
            }
            PushButton {
                objectName: "clearServers"
                visible: page.servers.list.count > 0
                quiet: true
                text: qsTr("Clear history")
                onClicked: clearAsk.open()
            }
        }
        // Any game by place id or link, not only one from the history.
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: joinRow.implicitHeight + Style.unit * 3
            radius: Style.radius
            color: Style.overPicture
                ? Qt.alpha(Qt.tint(Kirigami.Theme.backgroundColor, Qt.alpha(Kirigami.Theme.textColor, Style.raised)),
                           Style.surface)
                : Qt.alpha(Kirigami.Theme.textColor, Style.raised)
            border.color: joinField.invalid ? Kirigami.Theme.negativeTextColor : Qt.alpha(Kirigami.Theme.textColor, Style.divider)

            RowLayout {
                id: joinRow

                function submit() {
                    if (page.servers.join(joinField.text))
                        joinField.text = ""
                    else
                        joinField.invalid = joinField.text.trim() !== ""
                }

                anchors.fill: parent
                anchors.leftMargin: Style.unit * 1.5
                anchors.rightMargin: Style.unit
                spacing: Style.unit * 2

                Field {
                    id: joinField

                    objectName: "joinGame"
                    Layout.fillWidth: true
                    name: qsTr("Join a game")
                    placeholderText: qsTr("Join a game by ID or roblox.com link")
                    enabled: page.backend.launch.available && !page.backend.launch.starting
                        && !page.backend.updates.downloading && !page.backend.updates.notInstalled
                    background: null
                    onTextChanged: joinField.invalid = false
                    onAccepted: if (!page.servers.joining) joinRow.submit()
                }
                // Flat like the update banner's button: Play stays the only accent button in the window.
                PushButton {
                    objectName: "joinGameButton"
                    text: page.servers.joining ? qsTr("Joining…") : qsTr("Join")
                    enabled: joinField.enabled && !page.servers.joining && joinField.text.trim() !== ""
                    onClicked: joinRow.submit()
                }
            }
        }
        MessageLine {
            visible: joinField.invalid
            Layout.fillWidth: true
            text: qsTr("That isn't a place ID, a roblox.com game link or a private server link")
            tone: "bad"
        }
        MessageLine {
            visible: page.servers.error !== ""
            Layout.fillWidth: true
            text: page.servers.error
            tone: "bad"
        }
        MessageLine {
            objectName: "serversCleared"
            visible: page.servers.canUndoClear
            Layout.fillWidth: true
            text: qsTr("Server history cleared.")
            tone: "info"
            actionText: qsTr("Undo")
            dismissible: true
            onTriggered: page.servers.undoClear()
            onDismissed: page.servers.dismissClear()
        }
        EmptyState {
            visible: page.servers.list.count === 0
            Layout.fillWidth: true
            Layout.topMargin: Style.unit * 12
            glyph: "servers"
            heading: page.servers.historyOff ? qsTr("Server history is off") : qsTr("No servers yet")
            text: page.servers.historyOff
                ? qsTr("Set Servers kept above 0 in Settings, under System > Launcher, to list the servers you play on.")
                : qsTr("Servers you play on show up here, so you can get back into them.")
        }
        Repeater {
            model: page.servers.list

            ServerRow {
                id: entry

                required property int index
                required placeId
                required name
                required played
                required publicServer
                required rejoinable
                required thumbnail
                required thumbnailLoading
                required region
                required playTime
                required inviteLink

                visible: entry.index >= page.first && entry.index < page.first + page.pageSize
                Layout.fillWidth: true
                removable: true
                shortcuts: page.backend.shortcuts
                busy: !page.backend.launch.available || page.backend.launch.starting || page.backend.updates.downloading
                    || page.backend.updates.notInstalled || page.servers.joining
                onRejoined: page.servers.rejoin(entry.index)
                onCopied: {
                    page.backend.desktop.copy(entry.inviteLink)
                    page.backend.say(qsTr("Copied the server link"))
                }
                onRemoved: page.servers.remove(entry.index)
            }
        }
        RowLayout {
            objectName: "serverPager"
            visible: page.pageCount > 1
            Layout.fillWidth: true
            spacing: Style.unit

            Words {
                objectName: "serverRange"
                Layout.fillWidth: true
                Layout.leftMargin: Style.unit
                text: qsTr("%1–%2 of %3").arg(page.first + 1)
                    .arg(Math.min(page.first + page.pageSize, page.servers.list.count)).arg(page.servers.list.count)
                font.pixelSize: Style.textSmall
                color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
            }
            PushButton {
                objectName: "previousServers"
                quiet: true
                glyph: "chevron"
                rotation: 90
                tip: qsTr("Newer servers")
                enabled: page.shown > 0
                onClicked: page.turn(-1)
            }
            PushButton {
                objectName: "nextServers"
                quiet: true
                glyph: "chevron"
                rotation: -90
                tip: qsTr("Older servers")
                enabled: page.shown < page.pageCount - 1
                onClicked: page.turn(1)
            }
        }
    }

    Ask {
        id: clearAsk

        heading: qsTr("Clear server history?")
        text: qsTr("Every server and the play time counted leave the list. Nightcap adds the ones you play on from now.")
        acceptText: qsTr("Clear")
        rejectText: qsTr("Keep")
        destructive: true
        onAccepted: page.servers.clear()
    }
}
