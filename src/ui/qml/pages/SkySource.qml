// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick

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

        SystemFileDialog {
            title: qsTr("Import Skies")
            nameFilters: [qsTr("Zip files (*.zip)")]
            Component.onCompleted: open()
            onAccepted: {
                menu.sky.importFrom(selectedFile)
                picker.sourceComponent = null
            }
            onRejected: picker.sourceComponent = null
        }
    }
    Component {
        id: folder

        SystemFileDialog {
            title: qsTr("Import Skies")
            selectFolder: true
            Component.onCompleted: open()
            onAccepted: {
                menu.sky.importFrom(selectedFile)
                picker.sourceComponent = null
            }
            onRejected: picker.sourceComponent = null
        }
    }
}
