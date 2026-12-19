// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

RowLayout {
    id: file

    required property SettingItem item
    property string label: ""
    property string placeholder: ""
    property string path: file.item.value ?? ""

    spacing: Style.unit * 1.5

    Field {
        id: field

        Layout.fillWidth: true
        name: file.label
        detail: file.item.help
        value: file.path
        placeholderText: file.placeholder
        invalid: file.item.error !== ""
        onCommitted: text => {
            if (file.item.set(text))
                field.revert()
        }

        Connections {
            target: file.item
            function onFlushRequested() {
                field.flush()
            }
        }
    }
    PushButton {
        text: qsTr("Browse…")
        tip: qsTr("Choose a file for %1").arg(file.label)
        onClicked: picker.active = true
    }
    PushButton {
        visible: file.path !== ""
        quiet: true
        glyph: "close"
        tip: qsTr("Clear %1").arg(file.label)
        onClicked: file.item.set("")
    }

    Loader {
        id: picker

        active: false
        sourceComponent: SystemFileDialog {
            title: file.label
            nameFilters: file.item.fileFilter !== "" ? [file.item.fileFilter] : []
            Component.onCompleted: open()
            onAccepted: {
                file.item.set(selectedFile)
                picker.active = false
            }
            onRejected: picker.active = false
        }
    }
}
