// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

RowLayout {
    id: number

    property real value: 0
    property real minimum: 0
    property real maximum: 0
    property real step: 1
    property string unit: ""
    property string zeroLabel: ""
    property string name: ""
    property string detail: ""
    property int fieldWidth: Style.px(84)
    property bool stretch: false  // fill the row instead of keeping fieldWidth
    readonly property bool resting: number.value === 0 && number.zeroLabel !== "" && !field.activeFocus
    signal committed(real value)

    function flush() {
        field.flush()
    }
    function nudge(steps: int) {
        const next = Math.max(number.minimum, Math.min(number.maximum, number.value + steps * number.step))
        if (next !== number.value)
            number.committed(next)
    }

    spacing: Style.unit * 2

    Field {
        id: field

        implicitWidth: number.fieldWidth
        Layout.fillWidth: number.stretch
        value: number.resting ? number.zeroLabel : number.value.toFixed(0)
        name: number.name
        detail: number.detail
        suffix: number.unit
        inputMethodHints: Qt.ImhFormattedNumbersOnly
        Accessible.role: Accessible.SpinBox
        onCommitted: text => {
            // Held to 32 bits: anything longer turns into nonsense on its way to C++.
            const parsed = text === number.zeroLabel
                ? 0 : Math.max(-2147483648, Math.min(2147483647, Number.parseInt(text)))
            if (Number.isNaN(parsed) || parsed === number.value)
                field.revert()
            else
                number.committed(parsed)
        }
        Keys.onUpPressed: number.nudge(1)
        Keys.onDownPressed: number.nudge(-1)
    }
}
