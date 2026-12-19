// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

SettingRow {
    id: row

    required label
    required fill
    required property string note
    required property string placeholder
    required property string unit
    required property string zeroLabel
    required property string joiner
    required property var items
    required property list<string> keys
    required property string section
    required property int index

    // Set on the row that opens the right half of a split card.
    property bool opensColumn: false
    // Sliders' lowest points by key, where the card raises them.
    property var floors: ({})

    heading: row.section
    first: row.index === 0 || row.opensColumn
    hint: row.note
    item: row.items[0] as SettingItem

    Repeater {
        model: row.items

        RowLayout {
            id: part

            required property SettingItem modelData
            required property int index

            Layout.fillWidth: true
            spacing: Style.unit * 2

            Words {
                visible: part.index > 0 && row.joiner !== ""
                text: row.joiner
                opacity: Style.muted
            }
            SettingControl {
                setting: part.modelData
                label: row.items.length > 1 ? part.modelData.label : row.label
                placeholder: row.placeholder
                unit: row.unit
                zeroLabel: row.zeroLabel
                minimum: row.floors[part.modelData.key] ?? part.modelData.minimum
                inColumn: !row.fill
            }
        }
    }
}
