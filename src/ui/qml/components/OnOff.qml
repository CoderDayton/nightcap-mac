// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

// Off | On as two halves as wide as a dropdown, so on/off rows line up with the rest.
RowLayout {
    id: pair

    property string name: ""
    property string detail: ""
    property bool on: false
    signal flipped(bool on)

    spacing: Style.unit
    Accessible.role: Accessible.Grouping
    Accessible.name: pair.name
    Accessible.description: pair.detail

    Segment {
        Layout.fillWidth: true
        Layout.preferredWidth: 1
        text: qsTr("Off")
        groupName: pair.name
        accent: false
        on: !pair.on
        onClicked: if (pair.on) pair.flipped(false)
    }
    Segment {
        Layout.fillWidth: true
        Layout.preferredWidth: 1
        text: qsTr("On")
        groupName: pair.name
        on: pair.on
        onClicked: if (!pair.on) pair.flipped(true)
    }
}
