// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

// Home, Servers and the settings pages down the side.
Rectangle {
    id: bar

    required property RecordList pages
    // "home", "servers", or "" while a settings page shows.
    property string view: "home"
    property int current: 0
    property bool pagesShown: true
    property bool compact: false
    // The window's width; the bar takes 22% of it, between 248 and 340.
    property real room: 0
    // How solid the background is, from launcher.window_opacity.
    property real fill: 1
    // The bar's colour at full opacity, also for the fade that hides entries.
    readonly property color solid: Qt.tint(Kirigami.Theme.backgroundColor, Qt.alpha(Kirigami.Theme.textColor, 0.03))
    signal picked(int index)
    signal homeRequested
    signal serversRequested
    signal searchRequested
    signal aboutRequested

    implicitWidth: bar.compact ? Style.px(64) : Math.round(Math.max(Style.px(248), Math.min(Style.px(340), bar.room * 0.22)))
    // A touch lighter at the top, settling to the bar's own shade at the foot.
    gradient: Gradient {
        GradientStop {
            position: 0
            color: Qt.alpha(Qt.tint(Kirigami.Theme.backgroundColor, Qt.alpha(Kirigami.Theme.textColor, 0.055)), bar.fill)
        }
        GradientStop {
            position: 0.55
            color: Qt.alpha(bar.solid, bar.fill)
        }
    }
    Accessible.role: Accessible.Pane
    Accessible.name: qsTr("Pages")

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
                    text: "Nightcap"
                    font.pixelSize: Style.textTitle + 4
                    font.weight: Font.Bold
                    color: Kirigami.Theme.textColor
                    Accessible.role: Accessible.Heading
                }
                Text {
                    text: qsTr("Launcher and settings")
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
                    : Qt.alpha(Kirigami.Theme.textColor, search.hovered ? Style.hairline * 1.6 : Style.hairline)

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
            }

            HoverHandler {
                cursorShape: Qt.PointingHandCursor
            }

            QQC2.ToolTip.visible: bar.compact && search.hovered
            QQC2.ToolTip.text: qsTr("Search settings (Ctrl+F)")
            QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
        }

        // Ten entries and three headings outgrow a short window; the list scrolls then.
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
                parent: bar
                x: bar.width - width - 2
                y: content.y + list.y
                height: list.height
                policy: list.interactive ? QQC2.ScrollBar.AsNeeded : QQC2.ScrollBar.AlwaysOff
            }

            // A faded edge and a chevron while entries hide below; clicking it scrolls to the end.
            Rectangle {
                id: more

                objectName: "moreHint"
                parent: list
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: Style.px(40)
                opacity: list.interactive && list.contentY + list.height < list.contentHeight - 1 ? 1 : 0
                visible: more.opacity > 0
                // Over a see-through bar the fade would stack into a darker band, so only the chevron shows.
                gradient: Gradient {
                    GradientStop { position: 0; color: Qt.alpha(bar.solid, 0) }
                    GradientStop { position: 0.7; color: bar.fill < 1 ? Qt.alpha(bar.solid, 0) : bar.solid }
                }

                Behavior on opacity {
                    NumberAnimation {
                        duration: Style.normal
                    }
                }

                Glyph {
                    id: chevron

                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: Style.unit
                    name: "chevron"
                    size: 16
                    opacity: 0.45
                }
                // Only the chevron takes clicks, so the half-shown entry under the fade stays clickable.
                MouseArea {
                    anchors.centerIn: chevron
                    width: Style.px(32)
                    height: Style.px(24)
                    cursorShape: Qt.PointingHandCursor
                    onClicked: list.contentY = list.contentHeight - list.height
                }
            }

            ColumnLayout {
                id: nav

                objectName: "navColumn"
                width: list.width
                spacing: Style.unit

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
                    Layout.fillWidth: true
                    text: qsTr("Servers")
                    glyph: "servers"
                    current: bar.view === "servers"
                    compact: bar.compact
                    onClicked: bar.serversRequested()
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
                            Layout.topMargin: Style.unit * 3
                            Layout.leftMargin: Style.unit * 3
                            text: entry.heading
                            font.pixelSize: Style.textSmall
                            font.weight: Font.DemiBold
                            color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
                            elide: Text.ElideRight
                            Accessible.role: Accessible.Heading
                        }
                        Rectangle {
                            visible: bar.compact && entry.heading !== ""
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
                    }
                }
            }
        }
    }
}
