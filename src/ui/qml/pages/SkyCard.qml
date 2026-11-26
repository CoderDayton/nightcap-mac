// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

SettingsCard {
    id: card

    readonly property SkyController sky: card.backend.sky

    hiddenKeys: ["sky", "sky_library"]
    Component.onCompleted: card.sky.load()

    headerItems: [
        PushButton {
            id: importButton

            text: qsTr("Import…")
            tip: qsTr("Add skies from a folder or a zip file")
            enabled: !card.sky.importing
            onClicked: source.open()

            SkySource {
                id: source

                sky: card.sky
            }
        },
        PushButton {
            text: qsTr("Open library")
            tip: qsTr("Opens the folder that holds your skies")
            onClicked: card.backend.desktop.openFolder(card.sky.libraryFolder)
        }
    ]

    lead: [
        Item {
            Layout.fillWidth: true
            Layout.topMargin: Style.unit * 2
            Layout.bottomMargin: Style.unit * 2
            implicitHeight: grid.implicitHeight

            DropArea {
                id: drop

                anchors.fill: parent
                keys: ["text/uri-list"]
                enabled: !card.sky.importing
                onDropped: event => {
                    if (event.urls.length > 0)
                        card.sky.importFrom(event.urls[0])
                }
            }
            GridLayout {
                id: grid

                objectName: "skies"
                anchors.left: parent.left
                width: Math.min(implicitWidth, parent.width)
                columns: Math.max(1, Math.floor((parent.width + columnSpacing) / (Style.skyTile + columnSpacing)))
                columnSpacing: Style.unit * 2.5
                rowSpacing: Style.unit * 3
                uniformCellWidths: true
                Accessible.role: Accessible.List
                Accessible.name: qsTr("Skies")

                Repeater {
                    model: card.sky.tiles

                    SkyTile {
                        sky: card.sky
                        desktop: card.backend.desktop
                        onRenameRequested: name => naming.ask(name)
                    }
                }
                SkyDropTile {
                    active: drop.containsDrag
                    enabled: !card.sky.importing
                    onClicked: tileSource.open()

                    SkySource {
                        id: tileSource

                        sky: card.sky
                    }
                }
            }
        },
        RowLayout {
            Layout.fillWidth: true
            Layout.bottomMargin: Style.unit * 2
            visible: card.sky.importing
            spacing: Style.unit * 2.5

            NoteLabel {
                Layout.fillWidth: false
                Layout.maximumWidth: card.width * 0.5
                text: card.sky.progress
                maximumLineCount: 1
            }
            Meter {
                Layout.fillWidth: true
                name: qsTr("Import progress")
                detail: card.sky.progress
            }
            LinkButton {
                text: qsTr("Cancel")
                onClicked: card.sky.cancelImport()
            }
        },
        MessageLine {
            visible: card.sky.note !== "" && !card.sky.importing
            text: card.sky.note
            tone: "info"
            actionText: card.sky.canUndoRemove ? qsTr("Undo") : ""
            dismissible: true
            onTriggered: card.sky.undoRemove()
            onDismissed: card.sky.dismiss()
        },
        MessageLine {
            visible: card.sky.error !== ""
            text: card.sky.error
            tone: "bad"
            dismissible: true
            onDismissed: card.sky.dismiss()
        }
    ]

    SkyNameSheet {
        id: naming

        objectName: "skyNameSheet"
        sky: card.sky
    }
}
