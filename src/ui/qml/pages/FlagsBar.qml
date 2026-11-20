// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

ColumnLayout {
    id: bar

    required property FFlagsController fflags
    readonly property bool usable: bar.fflags.ready && !bar.fflags.busy
    readonly property bool hasPreset: bar.fflags.preset !== ""
    signal nameRequested(string mode)
    signal deleteRequested
    signal textRequested

    spacing: Style.unit * 2.5

    RowLayout {
        Layout.fillWidth: true
        spacing: Style.unit * 2

        Words {
            text: qsTr("Preset")
            opacity: Style.muted
        }
        Combo {
            Layout.fillWidth: true
            Layout.minimumWidth: 110
            Layout.maximumWidth: 170
            name: qsTr("Preset")
            detail: qsTr("The set of flags Roblox starts with")
            enabled: bar.usable && bar.hasPreset
            options: bar.fflags.presetChoices
            current: bar.fflags.preset
            onPicked: value => bar.fflags.choose(value)
        }
        PushButton {
            text: qsTr("New")
            tip: qsTr("Start an empty preset")
            enabled: bar.usable
            onClicked: bar.nameRequested("new")
        }
        PushButton {
            text: qsTr("Duplicate")
            tip: qsTr("Copy this preset under a new name")
            enabled: bar.usable && bar.hasPreset
            onClicked: bar.nameRequested("duplicate")
        }
        PushButton {
            text: qsTr("Rename")
            enabled: bar.usable && bar.hasPreset
            onClicked: bar.nameRequested("rename")
        }
        PushButton {
            text: qsTr("Delete")
            tip: qsTr("Remove this preset")
            enabled: bar.usable && bar.fflags.presets.length > 1
            onClicked: bar.deleteRequested()
        }
        Item {
            Layout.fillWidth: true
        }
        PushButton {
            text: qsTr("Edit as text")
            tip: qsTr("Edit this preset's flags as JSON")
            enabled: bar.usable && bar.hasPreset
            onClicked: bar.textRequested()
        }
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: Style.unit * 2.5

        Field {
            id: search

            Layout.fillWidth: true
            name: qsTr("Search flags")
            placeholderText: qsTr("Search flags…")
            value: bar.fflags.query
            onTextEdited: bar.fflags.query = search.text
        }
        Segmented {
            name: qsTr("Show")
            options: [
                {
                    "value": "all",
                    "label": qsTr("All")
                },
                {
                    "value": "on",
                    "label": qsTr("On")
                },
                {
                    "value": "changed",
                    "label": qsTr("Changed")
                }
            ]
            current: bar.fflags.filter
            onPicked: value => bar.fflags.filter = value
        }
    }
}
