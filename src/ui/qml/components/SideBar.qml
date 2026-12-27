// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

// Home, Servers and the settings pages down the side; the Studio side has Experiences in Servers' place and only its
// own pages.
Rectangle {
    id: bar

    required property RecordList pages
    // "home", "servers", "experiences", "aitools", or "" while a settings page shows.
    property string view: "home"
    property int current: 0
    property bool pagesShown: true
    property bool compact: false
    // "player" or "studio"; the list fades in again when it changes.
    property string side: "player"
    // The pageIds to list, each under its own section; empty lists every page.
    property var only: []
    // The brand row's icon and the version under the name.
    property string iconSource: ""
    property string version: ""
    // The window's width; the bar takes 22% of it, between 248 and 340.
    property real room: 0
    // How solid the background is, from launcher.window_opacity.
    property real fill: 1
    // The bar's colour at full opacity.
    readonly property color solid: Qt.tint(Kirigami.Theme.backgroundColor, Qt.alpha(Kirigami.Theme.textColor, 0.03))
    signal picked(int index)
    signal homeRequested
    signal serversRequested
    signal experiencesRequested
    signal aiToolsRequested
    signal searchRequested
    signal aboutRequested

    onSideChanged: sideFade.restart()

    // The width open, which the dock's app switch follows even while the bar is compact.
    readonly property real openWidth: Math.round(Math.max(Style.px(248), Math.min(Style.px(340), bar.room * 0.22)))

    implicitWidth: bar.compact ? Style.px(64) : bar.openWidth
    color: Qt.alpha(bar.solid, bar.fill)
    Accessible.role: Accessible.Pane
    Accessible.name: qsTr("Pages")

    HoverHandler {
        id: pointer
    }

    Rectangle {
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.right: parent.right
        width: 1
        color: Qt.alpha(Kirigami.Theme.textColor, 0.1)
    }

    ColumnLayout {
        id: content

        anchors.fill: parent
        anchors.margins: bar.compact ? Style.unit * 3 : Style.unit * 3.5
        anchors.rightMargin: (bar.compact ? Style.unit * 3 : Style.unit * 3.5) + 1
        // The dock below already sets the list apart.
        anchors.bottomMargin: Style.unit
        spacing: Style.unit

        // The brand: the whole row opens About.
        T.Button {
            id: brand

            objectName: "brand"
            Layout.fillWidth: true
            Layout.bottomMargin: Style.unit * 2
            implicitHeight: Style.px(56)
            hoverEnabled: true
            Accessible.name: qsTr("About Nightcap")
            onClicked: bar.aboutRequested()
            Keys.onReturnPressed: brand.clicked()
            Keys.onEnterPressed: brand.clicked()

            contentItem: Item {
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: bar.compact ? 0 : Style.unit * 1.5
                    anchors.rightMargin: bar.compact ? 0 : Style.unit * 2.5
                    spacing: Style.unit * 1.5

                    Image {
                        Layout.alignment: Qt.AlignCenter
                        Layout.fillWidth: bar.compact
                        Layout.preferredWidth: Style.px(bar.compact ? 40 : 30)
                        Layout.preferredHeight: Style.px(bar.compact ? 40 : 30)
                        source: bar.iconSource
                        sourceSize: Qt.size(Style.px(40), Style.px(40))
                        fillMode: Image.PreserveAspectFit
                        Accessible.ignored: true
                    }
                    ColumnLayout {
                        visible: !bar.compact
                        Layout.fillWidth: true
                        spacing: 1

                        Words {
                            Layout.fillWidth: true
                            text: bar.side === "studio" ? "Nightcap Studio" : "Nightcap"
                            font.pixelSize: Style.textTitle
                            // Shrinks before it cuts "Nightcap Studio" short.
                            fontSizeMode: Text.HorizontalFit
                            minimumPixelSize: Style.textBody
                            font.weight: Font.Bold
                            elide: Text.ElideRight
                            Accessible.role: Accessible.Heading
                        }
                        Words {
                            objectName: "brandVersion"
                            Layout.fillWidth: true
                            text: qsTr("Mac edition · %1").arg(bar.version)
                            font.pixelSize: Style.textSmall
                            color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
                            elide: Text.ElideRight
                        }
                    }
                    Glyph {
                        visible: !bar.compact
                        name: "chevron"
                        rotation: -90
                        size: 14
                        color: Qt.alpha(Kirigami.Theme.textColor, brand.hovered ? 0.95 : Style.muted)
                    }
                }
            }

            background: Rectangle {
                radius: Style.radius + 2
                color: Qt.alpha(Kirigami.Theme.textColor, brand.down ? Style.hover : brand.hovered ? Style.fill : 0)
                border.width: brand.visualFocus ? 2 : 1
                border.color: brand.visualFocus ? Kirigami.Theme.highlightColor
                    : Qt.alpha(Kirigami.Theme.textColor, brand.hovered ? 0.08 : 0)

                Behavior on color {
                    ColorAnimation {
                        duration: Style.fast
                    }
                }
            }

            HoverHandler {
                cursorShape: Qt.PointingHandCursor
            }

            QQC2.ToolTip.visible: brand.hovered
            QQC2.ToolTip.text: qsTr("About Nightcap")
            QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
        }

        T.Button {
            id: search

            visible: bar.pagesShown
            Layout.fillWidth: true
            Layout.bottomMargin: Style.unit * 3
            implicitHeight: Style.px(38)
            font.pixelSize: Style.textBody
            Accessible.name: qsTr("Search settings")
            Accessible.description: qsTr("Ctrl+F")
            onClicked: bar.searchRequested()

            contentItem: RowLayout {
                spacing: Style.unit * 3

                Glyph {
                    Layout.leftMargin: bar.compact ? 0 : Style.unit * 3
                    Layout.alignment: Qt.AlignHCenter
                    Layout.fillWidth: bar.compact
                    name: "search"
                    size: 18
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

            // Sunk into the bar: a darker well, shaded under its top edge and lit along its foot.
            background: Item {
                id: well

                readonly property bool deep: Style.luminance(Kirigami.Theme.backgroundColor) < 0.18

                Rectangle {
                    x: Style.radius
                    y: parent.height
                    width: parent.width - Style.radius * 2
                    height: 1
                    color: Qt.alpha("white", well.deep ? 0.035 : 0.4)
                }
                Rectangle {
                    anchors.fill: parent
                    radius: Style.radius
                    color: Qt.alpha("black", (well.deep ? 0.11 : 0.035) * (search.down ? 1.3 : search.hovered ? 0.7 : 1))
                    border.width: search.visualFocus ? 2 : 1
                    border.color: search.visualFocus ? Kirigami.Theme.highlightColor
                        : Qt.alpha("black", well.deep ? 0.18 : 0.07)

                    Behavior on color {
                        ColorAnimation {
                            duration: Style.fast
                        }
                    }

                    Rectangle {
                        x: Style.radius
                        y: 1
                        width: parent.width - Style.radius * 2
                        height: 2
                        color: Qt.alpha("black", well.deep ? 0.11 : 0.03)
                    }
                }
            }

            HoverHandler {
                cursorShape: Qt.PointingHandCursor
            }

            QQC2.ToolTip.visible: bar.compact && search.hovered
            QQC2.ToolTip.text: qsTr("Search settings (Ctrl+F)")
            QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
        }

        // Every entry fits at the launcher's first size; a shorter window scrolls the list.
        Flickable {
            id: list

            objectName: "pageList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: width
            contentHeight: nav.implicitHeight
            interactive: list.contentHeight > list.height
            boundsBehavior: Flickable.StopAtBounds
            clip: list.interactive
            // At the sidebar's edge, clear of the entries, instead of inside the column's margin.
            QQC2.ScrollBar.vertical: Scroller {
                id: scroller

                objectName: "pageScroller"
                parent: bar
                x: bar.width - width - 2
                y: content.y + list.y
                height: list.height
                implicitWidth: Style.px(8)
                near: pointer.hovered && list.contains(list.mapFromItem(bar, pointer.point.position))
                policy: list.interactive ? QQC2.ScrollBar.AsNeeded : QQC2.ScrollBar.AlwaysOff
            }

            // Moves the list without leaving it `moving`, so the next click reaches the entry under it.
            Kirigami.WheelHandler {
                target: list
                onWheel: scroller.poke()
            }

            // An arrow while entries hide below. It takes no input, so the entry under it gets every click.
            Glyph {
                id: more

                objectName: "moreHint"
                parent: list
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                anchors.bottomMargin: Style.unit
                visible: list.interactive && list.contentY + list.height < list.contentHeight - 1
                name: "chevron"
                size: 16
                opacity: 0.45
            }

            ColumnLayout {
                id: nav

                objectName: "navColumn"
                width: list.width
                spacing: Style.unit

                NumberAnimation {
                    id: sideFade

                    target: nav
                    property: "opacity"
                    from: 0
                    to: 1
                    duration: Style.normal
                    easing.type: Easing.OutCubic
                }

                NavItem {
                    objectName: "homeNav"
                    Layout.fillWidth: true
                    text: qsTr("Home")
                    glyph: "home"
                    current: bar.view === "home"
                    compact: bar.compact
                    onClicked: bar.homeRequested()
                }
                NavItem {
                    objectName: "serversNav"
                    visible: bar.side === "player"
                    Layout.fillWidth: true
                    text: qsTr("Servers")
                    glyph: "servers"
                    current: bar.view === "servers"
                    compact: bar.compact
                    onClicked: bar.serversRequested()
                }
                NavItem {
                    objectName: "experiencesNav"
                    visible: bar.side === "studio"
                    Layout.fillWidth: true
                    text: qsTr("Experiences")
                    glyph: "game"
                    current: bar.view === "experiences"
                    compact: bar.compact
                    onClicked: bar.experiencesRequested()
                }

                Repeater {
                    model: bar.pagesShown ? bar.pages : null

                    ColumnLayout {
                        id: entry

                        required property string pageId
                        required property string title
                        required property string glyph
                        required property string heading
                        required property string studioSection
                        required property int index
                        readonly property string shownHeading: bar.only.length === 0 ? entry.heading : entry.studioSection

                        visible: bar.only.length === 0 || bar.only.includes(entry.pageId)
                        Layout.fillWidth: true
                        spacing: Style.unit

                        Words {
                            visible: !bar.compact && entry.shownHeading !== ""
                            Layout.fillWidth: true
                            Layout.topMargin: Style.unit * 2
                            Layout.leftMargin: Style.unit * 3
                            text: entry.shownHeading
                            font.pixelSize: Style.textSmall
                            font.weight: Font.DemiBold
                            color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
                            elide: Text.ElideRight
                            Accessible.role: Accessible.Heading
                        }
                        Rectangle {
                            visible: bar.compact && entry.shownHeading !== ""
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
                            current: bar.view === "" && bar.current === entry.index
                            compact: bar.compact
                            onClicked: bar.picked(entry.index)
                        }
                        // AI tools is a view, not a settings page; it sits with Graphics under Create.
                        NavItem {
                            objectName: entry.pageId === "graphics" ? "aiToolsNav" : ""
                            visible: bar.side === "studio" && entry.pageId === "graphics"
                            Layout.fillWidth: true
                            text: qsTr("MCP")
                            glyph: "plug"
                            current: bar.view === "aitools"
                            compact: bar.compact
                            onClicked: bar.aiToolsRequested()
                        }
                    }
                }
            }
        }
    }
}
