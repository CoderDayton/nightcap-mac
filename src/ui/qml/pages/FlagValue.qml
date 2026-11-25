// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

RowLayout {
    id: control

    required property FlagRowBase flag

    spacing: Style.unit * 2.5

    Field {
        id: field

        Layout.preferredWidth: Style.px(130)
        mono: true
        name: qsTr("Value of %1").arg(control.flag.title)
        detail: qsTr("true, false, a whole number or text in quotes")
        value: control.flag.value
        onCommitted: text => {
            if (!control.flag.fflags.setValue(control.flag.key, text))
                field.revert()
        }
    }
    NoteLabel {
        Layout.fillWidth: false
        text: qsTr("Send")
    }
    Toggle {
        name: qsTr("Send %1").arg(control.flag.title)
        on: control.flag.on
        onFlipped: on => control.flag.fflags.setOn(control.flag.key, on)
    }
    PushButton {
        id: more

        quiet: true
        glyph: "more"
        tip: qsTr("More for %1").arg(control.flag.title)
        onClicked: menu.open()

        ActionMenu {
            id: menu

            name: more.tip

            MenuEntry {
                text: qsTr("Copy name")
                onChosen: control.flag.desktop.copy(control.flag.key)
            }
            MenuEntry {
                danger: true
                text: qsTr("Remove")
                onChosen: control.flag.fflags.removeFlag(control.flag.key)
            }
        }
    }
}
