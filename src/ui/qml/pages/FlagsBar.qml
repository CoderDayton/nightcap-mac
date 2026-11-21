// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

RowLayout {
    id: bar

    required property FFlagsController fflags
    readonly property bool usable: bar.fflags.ready && !bar.fflags.busy
    readonly property bool hasPreset: bar.fflags.preset !== ""
    signal nameRequested(string mode)
    signal deleteRequested

    spacing: Style.unit * 2

    Combo {
        Layout.preferredWidth: Style.px(180)
        name: qsTr("Preset")
        detail: qsTr("The set of flags Roblox starts with")
        enabled: bar.usable && bar.hasPreset
        options: bar.fflags.presetChoices
        current: bar.fflags.preset
        onPicked: value => bar.fflags.choose(value)
    }
    PushButton {
        id: more

        glyph: "more"
        tip: qsTr("Preset actions")
        enabled: bar.usable
        onClicked: menu.open()

        ActionMenu {
            id: menu

            name: more.tip

            MenuEntry {
                text: qsTr("New preset…")
                onChosen: bar.nameRequested("new")
            }
            MenuEntry {
                text: qsTr("Duplicate…")
                enabled: bar.hasPreset
                onChosen: bar.nameRequested("duplicate")
            }
            MenuEntry {
                text: qsTr("Rename…")
                enabled: bar.hasPreset
                onChosen: bar.nameRequested("rename")
            }
            MenuEntry {
                danger: true
                text: qsTr("Delete")
                enabled: bar.fflags.presets.length > 1
                onChosen: bar.deleteRequested()
            }
        }
    }
    Field {
        id: search

        Layout.fillWidth: true
        name: qsTr("Search flags")
        placeholderText: qsTr("Search flags…")
        value: bar.fflags.query
        onTextEdited: bar.fflags.query = search.text
    }
    Combo {
        Layout.preferredWidth: Style.px(150)
        name: qsTr("Show")
        detail: qsTr("Which flags the list shows")
        options: [
            {
                "value": "all",
                "label": qsTr("All flags")
            },
            {
                "value": "on",
                "label": qsTr("Turned on")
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
