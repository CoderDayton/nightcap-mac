// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

// Off: an outlined track with a small knob. On: the accent track, a larger knob
// with a check, so the state reads without colour. The knob stretches while pressed.
T.Switch {
    id: control

    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }

    property string name: ""
    property string detail: ""
    property bool on: false
    signal flipped(bool on)

    readonly property int trackWidth: Style.px(40)
    readonly property int trackHeight: Style.px(22)
    readonly property int knob: control.pressed ? Style.px(18) : control.checked ? Style.px(16) : Style.px(12)

    implicitWidth: control.trackWidth + Style.unit
    implicitHeight: Style.control
    padding: 0
    opacity: control.enabled ? 1 : Style.dim
    hoverEnabled: true
    checked: control.on
    onToggled: {
        const wanted = control.checked
        control.checked = Qt.binding(() => control.on)
        control.flipped(wanted)
    }
    Accessible.role: Accessible.CheckBox
    Accessible.name: control.name
    Accessible.description: control.detail
    Accessible.checked: control.checked

    Keys.onReturnPressed: control.toggle()
    Keys.onEnterPressed: control.toggle()

    indicator: Rectangle {
        id: track

        x: Style.unit / 2
        y: (control.height - height) / 2
        width: control.trackWidth
        height: control.trackHeight
        radius: height / 2
        color: control.checked ? Kirigami.Theme.highlightColor
            : Qt.alpha(Kirigami.Theme.textColor, control.hovered ? 0.12 : 0.07)
        border.width: control.checked ? 0 : 1.5
        border.color: Qt.alpha(Kirigami.Theme.textColor, control.hovered ? 0.5 : 0.36)

        Behavior on color {
            ColorAnimation {
                duration: Style.fast
            }
        }

        // Focus ring, 2 px clear of the track.
        Rectangle {
            anchors.fill: parent
            anchors.margins: -3
            radius: height / 2
            color: "transparent"
            border.width: 2
            border.color: Kirigami.Theme.highlightColor
            visible: control.visualFocus
        }

        Rectangle {
            id: halo

            readonly property real centre: thumb.x + thumb.width / 2

            x: halo.centre - width / 2
            y: (track.height - height) / 2
            width: Style.px(30)
            height: width
            radius: width / 2
            color: control.checked ? Kirigami.Theme.highlightColor : Kirigami.Theme.textColor
            opacity: control.pressed ? 0.18 : control.hovered ? 0.1 : 0

            Behavior on opacity {
                NumberAnimation {
                    duration: Style.fast
                }
            }
        }

        Rectangle {
            id: thumb

            readonly property real inset: (track.height - control.knob) / 2
            readonly property real stretch: control.pressed ? Style.px(4) : 0

            width: control.knob + thumb.stretch
            height: control.knob
            radius: height / 2
            x: control.checked ? track.width - width - thumb.inset : thumb.inset
            y: thumb.inset
            color: control.checked ? Kirigami.Theme.highlightedTextColor
                : Qt.alpha(Kirigami.Theme.textColor, control.hovered ? 0.75 : 0.6)

            Behavior on x {
                NumberAnimation {
                    duration: Style.normal
                    easing.type: Easing.OutCubic
                }
            }
            Behavior on width {
                NumberAnimation {
                    duration: Style.fast
                    easing.type: Easing.OutCubic
                }
            }
            Behavior on height {
                NumberAnimation {
                    duration: Style.fast
                    easing.type: Easing.OutCubic
                }
            }

            Glyph {
                anchors.centerIn: parent
                name: "check"
                size: 10
                color: Kirigami.Theme.highlightColor
                opacity: control.checked ? 1 : 0

                Behavior on opacity {
                    NumberAnimation {
                        duration: Style.fast
                    }
                }
            }
        }
    }
}
