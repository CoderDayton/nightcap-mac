// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick

// A number flag's value; FlagRow's switch sends it.
NumberField {
    id: control

    required property FlagRowBase flag

    name: control.flag.title
    detail: control.flag.subtitle
    value: control.flag.number
    minimum: control.flag.minimum
    maximum: control.flag.maximum
    step: control.flag.step
    stretch: true
    onCommitted: value => control.flag.fflags.setNumber(control.flag.key, value)
}
