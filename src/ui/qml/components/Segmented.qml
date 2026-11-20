// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick

Flow {
    id: group

    property var options: []
    property string current: ""
    property string name: ""
    signal picked(string value)

    spacing: Style.unit * 1.5
    Accessible.role: Accessible.Grouping
    Accessible.name: group.name

    Repeater {
        model: group.options

        Segment {
            id: segment

            required property var modelData

            text: segment.modelData.label
            on: group.current === segment.modelData.value
            groupName: group.name
            onClicked: group.picked(segment.modelData.value)
        }
    }
}
