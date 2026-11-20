// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

T.Switch {
    id: control

    property string name: ""
    property string detail: ""
    property bool on: false
    signal flipped(bool on)

    implicitWidth: 34
    implicitHeight: Style.control
    opacity: control.enabled ? 1 : Style.dim
    checked: control.on
    onToggled: {
        const wanted = control.checked
        control.checked = Qt.binding(() => control.on)
        control.flipped(wanted)
    }
    Accessible.name: control.name
    Accessible.description: control.detail

    Keys.onReturnPressed: control.toggle()
    Keys.onEnterPressed: control.toggle()

    indicator: Rectangle {
        y: (control.height - height) / 2
        width: 34
        height: 18
        radius: 9
        color: control.checked ? Kirigami.Theme.highlightColor : Qt.alpha(Kirigami.Theme.textColor, 0.22)
        border.width: control.visualFocus ? 2 : 0
        border.color: Kirigami.Theme.textColor

        Behavior on color {
            ColorAnimation {
                duration: Style.fast
            }
        }

        Rectangle {
            x: control.checked ? parent.width - width - 2 : 2
            y: 2
            width: 14
            height: 14
            radius: 7
            color: control.checked ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.backgroundColor

            Behavior on x {
                NumberAnimation {
                    duration: Style.fast
                    easing.type: Easing.OutCubic
                }
            }
        }
    }
}
