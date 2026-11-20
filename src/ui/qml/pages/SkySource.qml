// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Dialogs

ActionMenu {
    id: menu

    property SkyController sky: null

    name: qsTr("Import skies from")

    MenuEntry {
        text: qsTr("Zip file…")
        onChosen: picker.sourceComponent = file
    }
    MenuEntry {
        text: qsTr("Folder…")
        onChosen: picker.sourceComponent = folder
    }

    Loader {
        id: picker
    }
    Component {
        id: file

        FileDialog {
            title: qsTr("Import Skies")
            nameFilters: [qsTr("Zip files (*.zip)")]
            visible: true
            onAccepted: {
                menu.sky.importFrom(selectedFile)
                picker.sourceComponent = null
            }
            onRejected: picker.sourceComponent = null
        }
    }
    Component {
        id: folder

        FolderDialog {
            title: qsTr("Import Skies")
            visible: true
            onAccepted: {
                menu.sky.importFrom(selectedFolder)
                picker.sourceComponent = null
            }
            onRejected: picker.sourceComponent = null
        }
    }
}
