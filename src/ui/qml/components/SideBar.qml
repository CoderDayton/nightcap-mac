// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

// Pages down the side, with Play and Play in VR kept at the bottom.
Rectangle {
    id: bar

    required property RecordList pages
    required property LaunchController launch
    required property RestartController restart
    property int current: 0
    property bool pagesShown: true
    property bool compact: false
    // The window's width; the bar takes 22% of it, between 248 and 340.
    property real room: 0
    readonly property bool canPlay: bar.launch.available && !bar.launch.starting && !bar.restart.running
    readonly property string playState: bar.launch.error !== "" ? bar.launch.error
        : bar.launch.starting ? qsTr("Starting Nightcap…")
        : bar.restart.running ? qsTr("Nightcap is running")
        : !bar.launch.available ? qsTr("Nightcap's game program wasn't found")
        : ""
    signal picked(int index)
    signal searchRequested
    signal aboutRequested

    implicitWidth: bar.compact ? Style.px(64) : Math.round(Math.max(Style.px(248), Math.min(Style.px(340), bar.room * 0.22)))
    color: Qt.tint(Kirigami.Theme.backgroundColor, Qt.alpha(Kirigami.Theme.textColor, 0.03))
    Accessible.role: Accessible.Pane
    Accessible.name: qsTr("Pages")

    component LaunchButton: T.Button {
        id: launcher

        property string glyph: ""
        property bool primary: false
        property string tip: ""
        // Set when the button can't be used: it stays hoverable so the reason shows as its tooltip.
        property string blocked: ""
        readonly property bool live: launcher.enabled && launcher.blocked === ""
        readonly property color ink: launcher.primary ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor

        implicitHeight: Style.px(40)
        font.pixelSize: Style.textBody
        font.weight: Font.DemiBold
        opacity: launcher.live ? 1 : Style.dim
        Accessible.name: launcher.text
        Accessible.description: launcher.blocked !== "" ? launcher.blocked : launcher.tip

        Keys.onReturnPressed: launcher.clicked()
        Keys.onEnterPressed: launcher.clicked()

        contentItem: Item {
            Row {
                anchors.centerIn: parent
                spacing: Style.unit * 2

                Glyph {
                    anchors.verticalCenter: parent.verticalCenter
                    name: launcher.glyph
                    size: launcher.primary ? 15 : 18
                    color: launcher.ink
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: !bar.compact
                    text: launcher.text
                    font: launcher.font
                    color: launcher.ink
                }
            }
        }

        background: Rectangle {
            radius: Style.radius
            color: launcher.primary
                ? Qt.alpha(Kirigami.Theme.highlightColor, !launcher.live ? 1 : launcher.down ? 0.8 : launcher.hovered ? 0.9 : 1)
                : Qt.alpha(Kirigami.Theme.highlightColor, !launcher.live ? 0.06 : launcher.down ? 0.22 : launcher.hovered ? 0.14 : 0.06)
            border.width: launcher.visualFocus ? 2 : launcher.primary ? 0 : 1
            border.color: launcher.visualFocus && launcher.primary ? Kirigami.Theme.highlightedTextColor
                : Kirigami.Theme.highlightColor
        }

        QQC2.ToolTip.visible: launcher.hovered && (bar.compact || launcher.tip !== "" || launcher.blocked !== "")
        QQC2.ToolTip.text: launcher.blocked !== "" ? launcher.blocked : bar.compact ? launcher.text : launcher.tip
        QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
    }

    Rectangle {
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.right: parent.right
        width: 1
        color: Qt.alpha(Kirigami.Theme.textColor, 0.1)
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: bar.compact ? Style.unit * 3 : Style.unit * 3.5
        anchors.rightMargin: (bar.compact ? Style.unit * 3 : Style.unit * 3.5) + 1
        spacing: Style.unit

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: bar.compact ? 0 : Style.unit * 2
            Layout.topMargin: Style.unit
            Layout.bottomMargin: Style.unit * 3
            spacing: Style.unit * 2

            ColumnLayout {
                visible: !bar.compact
                spacing: 2

                Text {
                    text: qsTr("Settings")
                    font.pixelSize: Style.textTitle + 4
                    font.weight: Font.Bold
                    color: Kirigami.Theme.textColor
                    Accessible.role: Accessible.Heading
                }
                Text {
                    text: qsTr("Configure Nightcap")
                    font.pixelSize: Style.textBody
                    color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
                }
            }
            Item {
                visible: !bar.compact
                Layout.fillWidth: true
            }
            T.Button {
                id: brand

                Layout.fillWidth: bar.compact
                Layout.alignment: Qt.AlignVCenter
                implicitWidth: Style.px(32)
                implicitHeight: Style.px(32)
                Accessible.name: qsTr("About Nightcap")
                onClicked: bar.aboutRequested()

                contentItem: Item {
                    Glyph {
                        anchors.centerIn: parent
                        name: "info"
                        size: 16
                        color: Qt.alpha(Kirigami.Theme.textColor, brand.hovered ? 0.95 : Style.muted)
                    }
                }

                background: Rectangle {
                    radius: Style.radius
                    color: Qt.alpha(Kirigami.Theme.textColor, brand.down ? Style.tint : brand.hovered ? Style.hover : 0)
                    border.width: brand.visualFocus ? 2 : 0
                    border.color: Kirigami.Theme.highlightColor
                }

                QQC2.ToolTip.visible: brand.hovered
                QQC2.ToolTip.text: qsTr("About Nightcap")
                QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
            }
        }

        T.Button {
            id: search

            visible: bar.pagesShown
            Layout.fillWidth: true
            Layout.bottomMargin: Style.unit * 4
            implicitHeight: Style.px(38)
            font.pixelSize: Style.textBody
            Accessible.name: qsTr("Search settings")
            Accessible.description: qsTr("Ctrl+F")
            onClicked: bar.searchRequested()

            contentItem: RowLayout {
                spacing: Style.unit * 2.5

                Glyph {
                    Layout.leftMargin: bar.compact ? 0 : Style.unit * 3
                    Layout.alignment: Qt.AlignHCenter
                    Layout.fillWidth: bar.compact
                    name: "search"
                    size: 15
                    color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
                }
                Text {
                    visible: !bar.compact
                    Layout.fillWidth: true
                    text: qsTr("Search settings…")
                    font: search.font
                    color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
                }
                Rectangle {
                    visible: !bar.compact
                    Layout.rightMargin: Style.unit * 2
                    implicitWidth: hint.implicitWidth + Style.unit * 3
                    implicitHeight: hint.implicitHeight + Style.unit
                    radius: Style.radiusSmall - 2
                    color: "transparent"
                    border.width: 1
                    border.color: Qt.alpha(Kirigami.Theme.textColor, Style.hairline)

                    Text {
                        id: hint

                        anchors.centerIn: parent
                        text: qsTr("Ctrl F")
                        font.pixelSize: Style.textSmall - 1
                        color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
                    }
                }
            }

            background: Rectangle {
                radius: Style.radius
                color: Qt.alpha(Kirigami.Theme.textColor, search.down ? Style.tint : search.hovered ? Style.hover : Style.fill)
                border.width: search.visualFocus ? 2 : 1
                border.color: search.visualFocus ? Kirigami.Theme.highlightColor
                    : Qt.alpha(Kirigami.Theme.textColor, Style.hairline)
            }

            QQC2.ToolTip.visible: bar.compact && search.hovered
            QQC2.ToolTip.text: qsTr("Search settings (Ctrl+F)")
            QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
        }


        Repeater {
            model: bar.pagesShown ? bar.pages : null

            ColumnLayout {
                id: entry

                required property string title
                required property string glyph
                required property string heading
                required property int index

                Layout.fillWidth: true
                spacing: Style.unit

                Words {
                    visible: !bar.compact && entry.heading !== ""
                    Layout.fillWidth: true
                    Layout.topMargin: entry.index > 0 ? Style.unit * 3 : 0
                    Layout.leftMargin: Style.unit * 3
                    text: entry.heading.toUpperCase()
                    font.pixelSize: Style.px(11)
                    font.weight: Font.DemiBold
                    font.letterSpacing: 0.6
                    color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
                    elide: Text.ElideRight
                    Accessible.role: Accessible.Heading
                }
                Rectangle {
                    visible: bar.compact && entry.heading !== "" && entry.index > 0
                    Layout.fillWidth: true
                    Layout.topMargin: Style.unit
                    Layout.bottomMargin: Style.unit
                    implicitHeight: 1
                    color: Qt.alpha(Kirigami.Theme.textColor, Style.hairline)
                }
                NavItem {
                    Layout.fillWidth: true
                    text: entry.title
                    glyph: entry.glyph
                    current: bar.current === entry.index
                    compact: bar.compact
                    shortcut: qsTr("Ctrl+%1").arg(entry.index + 1)
                    onClicked: bar.picked(entry.index)
                }
            }
        }

        Item {
            Layout.fillHeight: true
        }

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: launchColumn.implicitHeight + (bar.compact ? 0 : Style.unit * 5)
            radius: Style.radius + 4
            color: bar.compact ? "transparent" : Qt.alpha(Kirigami.Theme.textColor, 0.04)
            border.width: bar.compact ? 0 : 1
            border.color: Qt.alpha(Kirigami.Theme.textColor, 0.09)

            ColumnLayout {
                id: launchColumn

                anchors.fill: parent
                anchors.margins: bar.compact ? 0 : Style.unit * 2.5
                spacing: Style.unit * 2

                Text {
                    objectName: "playState"
                    visible: !bar.compact && bar.playState !== ""
                    Layout.fillWidth: true
                    Layout.leftMargin: Style.unit
                    Layout.rightMargin: Style.unit
                    text: bar.playState
                    wrapMode: Text.Wrap
                    font.pixelSize: Style.textSmall
                    color: bar.launch.error !== "" ? Kirigami.Theme.negativeTextColor
                        : Qt.alpha(Kirigami.Theme.textColor, Style.muted)

                    TapHandler {
                        enabled: bar.launch.error !== ""
                        onTapped: bar.launch.dismissError()
                    }
                }
                LaunchButton {
                    objectName: "play"
                    Layout.fillWidth: true
                    primary: true
                    glyph: "play"
                    text: qsTr("Play")
                    enabled: bar.canPlay
                    onClicked: bar.launch.play(false)
                }
                LaunchButton {
                    id: playVr

                    objectName: "playVr"
                    Layout.fillWidth: true
                    glyph: "headset"
                    text: qsTr("Play in VR")
                    tip: qsTr("Starts Roblox in your headset this time")
                    enabled: bar.canPlay
                    blocked: bar.launch.vrReady ? "" : bar.launch.vrMissing.charAt(0).toUpperCase() + bar.launch.vrMissing.slice(1)
                    onClicked: if (playVr.live) bar.launch.play(true)
                }
            }
        }
    }
}
