// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

ColumnLayout {
    id: tile

    required property string name
    required property string label
    required property string kind
    required property bool current
    required property url preview
    required property bool reusable
    property SkyController sky: null
    property Desktop desktop: null
    readonly property bool hasMenu: tile.kind === "library" || tile.reusable
    signal renameRequested(string name)

    Layout.preferredWidth: Style.skyTile
    Layout.maximumWidth: Style.skyTile
    Layout.alignment: Qt.AlignTop
    spacing: Style.unit * 1.5

    T.AbstractButton {
        id: thumb

        Layout.fillWidth: true
        Layout.preferredHeight: Math.round(width * 0.62)
        enabled: tile.kind !== "custom" && !tile.sky.busy
        Accessible.role: Accessible.RadioButton
        Accessible.name: qsTr("Sky: %1").arg(tile.label)
        Accessible.description: tile.current ? qsTr("In use") : qsTr("Use this sky the next time Nightcap starts")
        Accessible.checkable: true
        Accessible.checked: tile.current
        Keys.onReturnPressed: thumb.clicked()
        Keys.onEnterPressed: thumb.clicked()
        onClicked: tile.sky.use(tile.kind, tile.name)

        background: Rectangle {
            radius: Style.radiusSmall
            border.width: tile.current || thumb.visualFocus ? 2 : 1
            border.color: tile.current || thumb.visualFocus ? Kirigami.Theme.highlightColor
                : Qt.alpha(Kirigami.Theme.textColor, thumb.hovered ? 0.4 : Style.hairline)
            gradient: Gradient {
                GradientStop {
                    position: 0
                    color: tile.kind === "roblox" ? "#5d8fd8" : Qt.alpha(Kirigami.Theme.textColor, 0.16)
                }
                GradientStop {
                    position: 1
                    color: tile.kind === "roblox" ? "#b9d4f2" : Qt.alpha(Kirigami.Theme.textColor, 0.06)
                }
            }
        }

        contentItem: Item {
            Image {
                anchors.fill: parent
                anchors.margins: 3
                visible: tile.preview.toString() !== ""
                source: tile.preview
                sourceSize.width: 256
                asynchronous: true
                fillMode: Image.PreserveAspectCrop
                clip: true
            }
        }
    }
    RowLayout {
        Layout.fillWidth: true
        Layout.minimumHeight: 22
        spacing: Style.unit

        Words {
            Layout.fillWidth: true
            text: tile.label
            font.pixelSize: Style.textSmall
            elide: Text.ElideRight
        }
        Glyph {
            visible: tile.current
            name: "check"
            size: 14
            color: Kirigami.Theme.highlightColor
        }
        PushButton {
            id: more

            visible: tile.hasMenu
            implicitWidth: 22
            implicitHeight: 22
            quiet: true
            glyph: "more"
            tip: qsTr("More for %1").arg(tile.label)
            onClicked: menu.open()

            ActionMenu {
                id: menu

                name: more.tip

                MenuEntry {
                    visible: tile.kind === "library" && !tile.current
                    enabled: !tile.sky.busy
                    text: qsTr("Use")
                    onChosen: tile.sky.use(tile.kind, tile.name)
                }
                MenuEntry {
                    visible: tile.kind === "library"
                    enabled: !tile.sky.busy
                    text: qsTr("Rename…")
                    onChosen: tile.renameRequested(tile.name)
                }
                MenuEntry {
                    visible: tile.kind === "library"
                    text: qsTr("Show in folder")
                    onChosen: tile.desktop.openFolder(tile.sky.folderOf(tile.name))
                }
                MenuEntry {
                    visible: tile.reusable
                    text: qsTr("Keep in library")
                    onChosen: tile.sky.keepCustom()
                }
                MenuEntry {
                    visible: tile.kind === "library"
                    enabled: !tile.sky.busy
                    danger: true
                    text: qsTr("Remove")
                    onChosen: tile.sky.remove(tile.name)
                }
            }
        }
    }
}
