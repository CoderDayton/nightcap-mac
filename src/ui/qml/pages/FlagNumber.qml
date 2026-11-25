// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

RowLayout {
    id: control

    required property FlagRowBase flag

    spacing: Style.unit * 2

    NumberField {
        name: control.flag.title
        detail: control.flag.subtitle
        value: control.flag.number
        minimum: control.flag.minimum
        maximum: control.flag.maximum
        step: control.flag.step
        onCommitted: value => control.flag.fflags.setNumber(control.flag.key, value)
    }
    NoteLabel {
        Layout.fillWidth: false
        text: qsTr("Send")
    }
    Toggle {
        name: qsTr("Send %1").arg(control.flag.title)
        detail: qsTr("Off leaves this to Roblox")
        on: control.flag.on
        onFlipped: on => control.flag.fflags.setOn(control.flag.key, on)
    }
}
