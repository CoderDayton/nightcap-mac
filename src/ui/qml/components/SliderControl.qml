// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

RowLayout {
    id: slider

    property real value: 0
    property real minimum: 0
    property real maximum: 100
    property real step: 1
    property string unit: ""
    property string zeroLabel: ""
    property string name: ""
    property string detail: ""
    signal committed(real value)

    // Saves once when a drag ends, not on every step of it.
    function commit() {
        const next = Math.round(track.value)
        if (next !== slider.value)
            slider.committed(next)
        // Moving the track broke its binding; a refused value springs back.
        track.value = Qt.binding(() => slider.value)
    }

    spacing: Style.unit * 3

    // The value leads, so the track ends where every other control does.
    Words {
        Layout.minimumWidth: Style.px(40)
        horizontalAlignment: Text.AlignRight
        text: Math.round(track.value) === 0 && slider.zeroLabel !== "" ? slider.zeroLabel
            : Math.round(track.value) + slider.unit
        font.pixelSize: Style.textBody
        font.features: { "tnum": 1 }
    }
    T.Slider {
        id: track

        implicitWidth: Style.px(140)
        Layout.fillWidth: true
        implicitHeight: Style.control
        from: slider.minimum
        to: slider.maximum
        stepSize: slider.step
        snapMode: T.Slider.SnapAlways
        value: slider.value
        live: true
        hoverEnabled: true
        opacity: track.enabled ? 1 : Style.dim
        Accessible.name: slider.name
        Accessible.description: slider.detail
        onPressedChanged: {
            if (!track.pressed)
                slider.commit()
        }
        onMoved: {
            if (!track.pressed)
                slider.commit()
        }

        background: Rectangle {
            x: track.leftPadding
            y: track.topPadding + (track.availableHeight - height) / 2
            width: track.availableWidth
            height: Style.px(4)
            radius: height / 2
            color: Qt.alpha(Kirigami.Theme.textColor, 0.22)

            Rectangle {
                width: track.visualPosition * parent.width
                height: parent.height
                radius: parent.radius
                color: Kirigami.Theme.highlightColor
            }
        }
        handle: Rectangle {
            x: track.leftPadding + track.visualPosition * (track.availableWidth - width)
            y: track.topPadding + (track.availableHeight - height) / 2
            width: Style.px(16)
            height: width
            radius: width / 2
            color: Kirigami.Theme.backgroundColor
            border.width: track.visualFocus ? 3 : 2
            border.color: track.visualFocus ? Kirigami.Theme.textColor : Kirigami.Theme.highlightColor
            scale: track.pressed ? 1.12 : track.hovered ? 1.06 : 1

            Behavior on scale {
                NumberAnimation {
                    duration: Style.fast
                }
            }
        }
    }
}
