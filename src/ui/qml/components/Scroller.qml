// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

// A thin overlay scrollbar with no groove: the desktop style's groove draws a line
// beside every scrolling list. It shows while scrolling or hovered and fades out 0.8 s after.
T.ScrollBar {
    id: bar

    // Kirigami's WheelHandler moves the view without making it `moving`, so `active` misses wheel scrolls; its
    // `wheel` signal calls this. Jumps made by code don't, so they never flash the bar.
    function poke() {
        bar.scrolled = true
        settle.restart()
    }

    property bool scrolled: false
    // The pointer is over what the bar scrolls; the view sets this when it wants the bar shown then.
    property bool near: false
    readonly property bool shown: bar.policy === T.ScrollBar.AlwaysOn
        || (bar.policy === T.ScrollBar.AsNeeded && bar.size < 1
            && (bar.active || bar.hovered || bar.scrolled || bar.near))

    implicitWidth: Style.px(10)
    implicitHeight: Style.px(10)
    padding: Style.px(2)
    minimumSize: 0.1
    visible: bar.policy !== T.ScrollBar.AlwaysOff && bar.size < 1

    Timer {
        id: settle

        interval: 150
        onTriggered: bar.scrolled = false
    }

    contentItem: Rectangle {
        implicitWidth: Style.px(6)
        implicitHeight: Style.px(6)
        radius: width / 2
        color: Kirigami.Theme.textColor
        opacity: !bar.shown ? 0 : bar.pressed ? 0.6 : bar.hovered ? 0.48 : 0.36

        Behavior on opacity {
            SequentialAnimation {
                PauseAnimation {
                    duration: bar.shown ? 0 : 800
                }
                NumberAnimation {
                    duration: Style.normal
                }
            }
        }
    }
}
