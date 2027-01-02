// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

SettingsCard {
    id: card

    readonly property ReplacementsController replacements: card.backend.replacements
    readonly property SettingItem systemCursor: card.backend.config.item("input.system_cursor")
    readonly property bool overridden: card.systemCursor !== null && card.systemCursor.value === true
    property string picking: ""

    Component.onCompleted: card.replacements.load()

    headerItems: [
        PushButton {
            text: qsTr("Open folder")
            tip: qsTr("Show your cursors and sounds, one folder each")
            onClicked: card.backend.desktop.openFolder(card.replacements.folder)
        }
    ]

    lead: [
        MessageLine {
            visible: card.overridden
            text: qsTr("System cursor is on in Game › Input, so the game uses your desktop's arrow, hand and text cursors instead.")
            tone: "warn"
        },
        MessageLine {
            visible: card.replacements.error !== "" && card.replacements.errorKind === "cursor"
            text: card.replacements.error
            tone: "bad"
            dismissible: true
            onDismissed: card.replacements.dismiss()
        },
        Flow {
            Layout.fillWidth: true
            Layout.topMargin: Style.unit * 2
            Layout.bottomMargin: Style.unit * 2
            spacing: Style.unit * 3

            Repeater {
                model: card.replacements.cursors

                ColumnLayout {
                    id: tile

                    required property var modelData
                    // The desktop has no shift lock cursor, so System cursor leaves this one alone.
                    readonly property bool overridden: card.overridden && tile.modelData.id !== "shift_lock"

                    enabled: !tile.overridden
                    opacity: tile.overridden ? Style.dim : 1
                    width: Style.pickerTile
                    spacing: Style.unit * 1.5

                    T.AbstractButton {
                        id: thumb

                        Layout.fillWidth: true
                        Layout.preferredHeight: Style.px(76)
                        enabled: !card.replacements.busy
                        Accessible.role: Accessible.Button
                        Accessible.name: qsTr("%1 cursor: %2").arg(tile.modelData.label).arg(tile.modelData.name)
                        Accessible.description: qsTr("Pick a PNG for this cursor")
                        Keys.onReturnPressed: thumb.clicked()
                        Keys.onEnterPressed: thumb.clicked()
                        onClicked: {
                            card.picking = tile.modelData.id
                            picker.active = true
                        }

                        background: Rectangle {
                            radius: Style.radiusSmall
                            color: Qt.alpha(Kirigami.Theme.textColor, thumb.down ? Style.tint : thumb.hovered ? Style.hover : Style.fill)
                            border.width: tile.modelData.custom || thumb.visualFocus ? 2 : 1
                            border.color: tile.modelData.custom || thumb.visualFocus ? Kirigami.Theme.highlightColor
                                : Qt.alpha(Kirigami.Theme.textColor, Style.hairline)
                        }

                        contentItem: Item {
                            Image {
                                anchors.centerIn: parent
                                width: Math.min(parent.width, parent.height) - Style.unit * 4
                                height: width
                                visible: tile.modelData.custom
                                source: tile.modelData.file
                                sourceSize.width: 128
                                sourceSize.height: 128
                                asynchronous: true
                                fillMode: Image.PreserveAspectFit
                            }
                            Words {
                                anchors.centerIn: parent
                                visible: !tile.modelData.custom
                                text: qsTr("Roblox's")
                                font.pixelSize: Style.textSmall
                                color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
                            }
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.minimumHeight: Style.px(22)
                        spacing: Style.unit

                        Words {
                            Layout.fillWidth: true
                            text: tile.modelData.label
                            font.pixelSize: Style.textSmall
                            elide: Text.ElideRight
                        }
                        PushButton {
                            visible: tile.modelData.custom
                            implicitWidth: Style.px(22)
                            implicitHeight: Style.px(22)
                            quiet: true
                            glyph: "reset"
                            tip: qsTr("Use Roblox's %1 cursor").arg(tile.modelData.label)
                            enabled: !card.replacements.busy
                            onClicked: card.replacements.reset(tile.modelData.id)
                        }
                    }
                }
            }
        }
    ]

    Loader {
        id: picker

        active: false
        sourceComponent: SystemFileDialog {
            title: qsTr("Choose a Cursor")
            nameFilters: [qsTr("PNG images (*.png)")]
            Component.onCompleted: open()
            onAccepted: {
                card.replacements.choose(card.picking, selectedFile)
                picker.active = false
            }
            onRejected: picker.active = false
        }
    }
}
