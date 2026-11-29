// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import org.kde.kirigami as Kirigami

Rectangle {
    id: meter

    property real percent: -1
    property string name: ""
    property string detail: ""
    readonly property bool unknown: meter.percent < 0

    // The sweep leaves the fill wherever it stopped; a known share fills from the left again.
    onUnknownChanged: {
        if (!meter.unknown)
            fill.x = 0
    }

    implicitWidth: 200
    implicitHeight: 6
    radius: 3
    color: Qt.alpha(Kirigami.Theme.textColor, 0.14)
    clip: true
    Accessible.role: Accessible.ProgressBar
    Accessible.name: meter.name
    Accessible.description: meter.unknown ? meter.detail : qsTr("%1 percent").arg(Math.round(meter.percent))

    Rectangle {
        id: fill

        height: parent.height
        radius: parent.radius
        color: Kirigami.Theme.highlightColor
        width: meter.unknown ? meter.width * 0.3 : meter.width * Math.min(100, meter.percent) / 100

        Behavior on width {
            enabled: !meter.unknown

            NumberAnimation {
                duration: Style.normal
            }
        }

        SequentialAnimation on x {
            running: meter.unknown && meter.visible && Style.normal > 0
            loops: Animation.Infinite

            NumberAnimation {
                from: -fill.width
                to: meter.width
                duration: 1400
            }
        }
    }
}
