// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

// The themes as tiles, each a small drawing of the launcher in its colors. The theme's own row stays hidden:
// the tiles set it.
SettingsCard {
    id: card

    component ThemeTile: T.AbstractButton {
        id: base

        property bool current: false
        readonly property bool flashing: blink.running

        function flash() {
            blink.restart()
        }

        // Over the drawing, as a row's flash lies over the row.
        Rectangle {
            id: glow

            z: 1
            anchors.fill: parent
            radius: Style.radius
            color: Kirigami.Theme.highlightColor
            opacity: 0

            SequentialAnimation {
                id: blink

                NumberAnimation { target: glow; property: "opacity"; to: 0.28; duration: Style.fast }
                PauseAnimation { duration: 500 }
                NumberAnimation { target: glow; property: "opacity"; to: 0; duration: 700 }
            }
        }
    }

    readonly property ThemeController themes: card.backend.theme

    hiddenKeys: ["launcher.theme"]
    lead: [
        Flow {
            id: tiles

            // Stands in for the hidden row when a search hit flashes it.
            readonly property string rowKey: "launcher.theme"

            function flash() {
                for (const child of tiles.children) {
                    const tile = child as ThemeTile
                    if (tile !== null && tile.current)
                        tile.flash()
                }
            }

            Layout.fillWidth: true
            Layout.topMargin: Style.unit * 2
            Layout.bottomMargin: Style.unit * 2
            spacing: Style.unit * 3
            Accessible.role: Accessible.List
            Accessible.name: qsTr("Themes")

            Repeater {
                // A count, so new colors redraw the tiles rather than rebuilding them and dropping keyboard focus.
                model: card.themes.themes.length

                ThemeTile {
                    id: tile

                    required property int index
                    readonly property var modelData: card.themes.themes[tile.index]

                    current: card.themes.current === tile.modelData.id

                    objectName: "theme_" + tile.modelData.id
                    width: Style.px(148)
                    height: thumb.height + label.implicitHeight + Style.unit * 4
                    Accessible.role: Accessible.RadioButton
                    Accessible.name: qsTr("Theme: %1").arg(tile.modelData.name)
                    Accessible.checkable: true
                    Accessible.checked: tile.current
                    Keys.onReturnPressed: tile.clicked()
                    Keys.onEnterPressed: tile.clicked()
                    onClicked: card.themes.choose(tile.modelData.id)

                    background: Rectangle {
                        radius: Style.radius
                        color: Qt.alpha(Kirigami.Theme.textColor, tile.hovered && !tile.current ? Style.fill : 0)
                        border.width: tile.current || tile.visualFocus ? 2 : 1
                        border.color: tile.current || tile.visualFocus ? Kirigami.Theme.highlightColor
                            : Qt.alpha(Kirigami.Theme.textColor, Style.hairline)

                        Behavior on color {
                            ColorAnimation {
                                duration: Style.fast
                            }
                        }
                    }

                    // The launcher in miniature: sidebar with the current page marked, and two cards.
                    Rectangle {
                        id: thumb

                        x: 3
                        y: 3
                        width: tile.width - 6
                        height: Math.round(width * 0.58)
                        radius: Style.radius - 2
                        color: tile.modelData.window
                        clip: true

                        Rectangle {
                            width: Math.round(parent.width * 0.3)
                            height: parent.height
                            color: Qt.tint(tile.modelData.window, Qt.alpha(tile.modelData.text, 0.04))

                            Column {
                                x: Style.unit * 1.5
                                y: Style.unit * 2
                                spacing: Style.unit * 1.5

                                Repeater {
                                    model: 4

                                    Rectangle {
                                        id: entry

                                        required property int index

                                        width: Math.round(thumb.width * 0.3) - Style.unit * 3
                                        height: Style.unit * 1.5
                                        radius: height / 2
                                        color: entry.index === 1 ? Qt.alpha(tile.modelData.accent, 0.7)
                                            : Qt.alpha(tile.modelData.text, 0.22)
                                    }
                                }
                            }
                        }
                        Column {
                            x: Math.round(parent.width * 0.3) + Style.unit * 2
                            y: Style.unit * 2
                            width: parent.width - x - Style.unit * 2
                            spacing: Style.unit * 1.5

                            Repeater {
                                model: 2

                                Rectangle {
                                    id: mini

                                    required property int index

                                    width: parent.width
                                    height: mini.index === 0 ? Style.unit * 7 : Style.unit * 5
                                    radius: Style.unit
                                    color: tile.modelData.card
                                    border.width: 1
                                    border.color: Qt.alpha(tile.modelData.text, 0.08)

                                    Rectangle {
                                        x: Style.unit * 1.5
                                        y: Style.unit * 1.5
                                        width: parent.width * 0.45
                                        height: Style.unit
                                        radius: height / 2
                                        color: Qt.alpha(tile.modelData.text, 0.5)
                                    }
                                    Rectangle {
                                        visible: mini.index === 0
                                        anchors.right: parent.right
                                        anchors.rightMargin: Style.unit * 1.5
                                        anchors.bottom: parent.bottom
                                        anchors.bottomMargin: Style.unit * 1.5
                                        width: Style.unit * 4
                                        height: Style.unit * 2
                                        radius: height / 2
                                        color: tile.modelData.accent
                                    }
                                }
                            }
                        }
                    }
                    ColumnLayout {
                        id: label

                        x: Style.unit * 2.5
                        y: thumb.y + thumb.height + Style.unit * 1.5
                        width: tile.width - Style.unit * 5
                        spacing: 0

                        Words {
                            Layout.fillWidth: true
                            text: tile.modelData.name
                            font.weight: tile.current ? Font.DemiBold : Font.Normal
                            elide: Text.ElideRight
                        }
                        Words {
                            Layout.fillWidth: true
                            text: tile.modelData.by
                            font.pixelSize: Style.textSmall
                            color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
                            elide: Text.ElideRight
                        }
                    }
                }
            }
        }
    ]
}
