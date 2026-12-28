// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// One past server: the place, when you played, Rejoin.
Rectangle {
    id: row

    property string name: ""
    property string played: ""
    // Where the server is, when the location lookup found it.
    property string region: ""
    // Time in this game in all, already worded.
    property string playTime: ""
    // Off where the row is too narrow for "played" after the time.
    property bool playedWord: true
    // The cached place icon's file URL; the game glyph stands in until it exists.
    property string thumbnail: ""
    // True while the icon is being fetched; a spinner stands in until it arrives.
    property bool thumbnailLoading: false
    property bool publicServer: true
    // False when the join has nothing to repeat (a party, say); Play then opens the place.
    property bool rejoinable: true
    // Shows the copy button; empty where the server has no link to share.
    property string inviteLink: ""
    property bool removable: false
    property bool busy: false
    // Replaces Rejoin and Play, for a row that isn't a server.
    property string action: ""
    // The wide experience picture in place of the square game icon.
    property bool art: false
    signal rejoined
    signal copied
    signal removed

    implicitHeight: content.implicitHeight + Style.unit * 5
    radius: Style.radius
    // Lifts a little under the pointer. Over a picture it carries the window color, as cards do, so the picture stays
    // faint behind it.
    readonly property real lift: pointer.hovered ? Style.raised + 0.025 : Style.raised
    color: Style.overPicture
        ? Qt.alpha(Qt.tint(Kirigami.Theme.backgroundColor, Qt.alpha(Kirigami.Theme.textColor, row.lift)), Style.surface)
        : Qt.alpha(Kirigami.Theme.textColor, row.lift)
    border.width: 1
    border.color: Qt.alpha(Kirigami.Theme.textColor, pointer.hovered ? Style.hairline : Style.divider)
    Accessible.role: Accessible.ListItem
    Accessible.name: row.name

    Behavior on color {
        ColorAnimation {
            duration: Style.fast
        }
    }
    Behavior on border.color {
        ColorAnimation {
            duration: Style.fast
        }
    }

    HoverHandler {
        id: pointer
    }

    RowLayout {
        id: content

        anchors.fill: parent
        anchors.leftMargin: Style.unit * 3
        anchors.rightMargin: Style.unit * 3
        spacing: Style.unit * 3

        Rectangle {
            implicitWidth: Style.px(row.art ? 92 : 52)
            implicitHeight: Style.px(52)
            radius: Style.radius
            color: Qt.alpha(Kirigami.Theme.highlightColor, 0.16)
            Accessible.ignored: true

            Glyph {
                anchors.centerIn: parent
                visible: icon.status !== Image.Ready && !spinner.running
                name: "game"
                size: 20
                color: Style.accentInk
            }
            // A three-quarter ring in the accent, turning while the icon loads.
            Canvas {
                id: spinner

                readonly property bool running: icon.status !== Image.Ready
                                                && (row.thumbnailLoading || icon.status === Image.Loading)
                property color ink: Style.accentInk

                anchors.centerIn: parent
                width: Style.px(22)
                height: Style.px(22)
                visible: spinner.running
                Accessible.role: Accessible.Animation
                Accessible.name: qsTr("Loading the game's icon")
                onInkChanged: spinner.requestPaint()
                onPaint: {
                    const context = spinner.getContext("2d")
                    const line = Style.px(2.5)
                    context.reset()
                    context.lineWidth = line
                    context.lineCap = "round"
                    context.strokeStyle = spinner.ink
                    context.beginPath()
                    context.arc(width / 2, height / 2, (width - line) / 2, 0, Math.PI * 1.5)
                    context.stroke()
                }

                RotationAnimator on rotation {
                    running: spinner.running
                    from: 0
                    to: 360
                    duration: 900
                    loops: Animation.Infinite
                }
            }
            // A plain Image: the corners are baked into the cached file.
            Image {
                id: icon

                anchors.fill: parent
                visible: icon.status === Image.Ready
                opacity: icon.visible ? 1 : 0
                Behavior on opacity {
                    NumberAnimation { duration: Style.normal }
                }
                source: row.art ? "" : row.thumbnail
                sourceSize.width: Style.px(96)
                sourceSize.height: Style.px(96)
                fillMode: Image.PreserveAspectFit
                smooth: true
                mipmap: true
                asynchronous: true
            }
            Rectangle {
                anchors.fill: parent
                visible: icon.visible
                radius: Style.radius
                color: "transparent"
                border.width: 1
                border.color: Qt.alpha(Kirigami.Theme.textColor, 0.12)
            }
            Loader {
                anchors.fill: parent
                active: row.art
                sourceComponent: ExperienceArt {
                    name: row.name
                    thumbnail: row.thumbnail
                    loading: row.thumbnailLoading
                }
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            spacing: 2

            Words {
                Layout.fillWidth: true
                text: row.name
                elide: Text.ElideRight
                maximumLineCount: 1
                font.pixelSize: Style.textSheet
                font.weight: Font.DemiBold
            }
            Words {
                objectName: "serverDetails"
                Layout.fillWidth: true
                // The city before play time: play time is per game, so only the city tells two of its servers apart.
                text: [row.publicServer ? "" : qsTr("Private server"), row.played, row.region,
                       row.playTime !== "" && row.playedWord ? qsTr("%1 played").arg(row.playTime) : row.playTime].filter(part => part !== "").join(" · ")
                elide: Text.ElideRight
                maximumLineCount: 1
                font.pixelSize: Style.textSmall
                color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
            }
        }
        // Before Rejoin, so a row without it keeps its other buttons in line with the rest.
        PushButton {
            objectName: "copyServerLink"
            visible: row.inviteLink !== ""
            quiet: true
            glyph: "copy"
            tip: qsTr("Copy a link friends can join this server with")
            Accessible.name: qsTr("Copy a link to %1").arg(row.name)
            onClicked: row.copied()
        }
        PushButton {
            objectName: "rejoin"
            // Rejoin's width, so Play lines up with it on both sides.
            Layout.minimumWidth: Style.px(90)
            implicitHeight: Style.px(34)
            text: row.action !== "" ? row.action : row.rejoinable ? qsTr("Rejoin") : qsTr("Play")
            glyph: "play"
            tip: row.action !== "" ? ""
                : !row.rejoinable ? qsTr("This join can't be repeated by link; this opens the place")
                : row.publicServer ? qsTr("Joins the same server, or another one if it has shut down")
                : qsTr("Joins the private server the way you joined it before")
            enabled: !row.busy
            onClicked: row.rejoined()
        }
        PushButton {
            objectName: "removeServer"
            visible: row.removable
            quiet: true
            glyph: "close"
            tip: qsTr("Remove from the list")
            Accessible.name: qsTr("Remove %1").arg(row.name)
            onClicked: row.removed()
        }
    }
}
