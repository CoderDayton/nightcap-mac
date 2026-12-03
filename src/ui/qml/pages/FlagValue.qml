// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick

// A flag you added by name; FlagRow's switch sends it.
Field {
    id: field

    required property FlagRowBase flag

    mono: true
    name: qsTr("Value of %1").arg(field.flag.title)
    detail: qsTr("true, false, a whole number or text in quotes")
    value: field.flag.value
    onCommitted: text => {
        if (!field.flag.fflags.setValue(field.flag.key, text))
            field.revert()
    }
}
