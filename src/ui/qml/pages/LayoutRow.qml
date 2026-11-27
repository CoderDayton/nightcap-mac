// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

SettingRow {
    id: row

    required label
    required wide
    required fill
    required property string note
    required property string placeholder
    required property string unit
    required property string zeroLabel
    required property string joiner
    required property bool together
    required property var items
    required property list<string> keys

    hint: row.note
    item: row.items[0] as SettingItem

    Repeater {
        model: row.items

        RowLayout {
            id: part

            required property SettingItem modelData
            required property int index

            Layout.fillWidth: !row.together
            spacing: Style.unit * 2

            Words {
                visible: part.index > 0 && row.joiner !== ""
                text: row.joiner
                opacity: Style.muted
            }
            Segment {
                visible: row.together
                multi: true
                text: part.modelData.label
                groupName: row.label
                on: part.modelData.value === true
                onClicked: part.modelData.set(!on)
            }
            SettingControl {
                active: !row.together
                visible: active
                setting: part.modelData
                label: row.items.length > 1 ? part.modelData.label : row.label
                placeholder: row.placeholder
                unit: row.unit
                zeroLabel: row.zeroLabel
                inColumn: !row.fill
            }
        }
    }
    // Keeps grouped buttons together at the start of the column.
    Item {
        visible: row.together
        Layout.fillWidth: true
    }
}
