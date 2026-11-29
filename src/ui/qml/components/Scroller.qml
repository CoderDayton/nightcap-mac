// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

// A thin overlay scrollbar with no groove: the desktop style's groove draws a line
// beside every scrolling list. It shows while scrolling or hovered and fades out 0.8 s after.
T.ScrollBar {
    id: bar

    readonly property bool shown: bar.policy === T.ScrollBar.AlwaysOn
        || (bar.policy === T.ScrollBar.AsNeeded && bar.size < 1 && (bar.active || bar.hovered))

    implicitWidth: Style.px(8)
    implicitHeight: Style.px(8)
    padding: Style.px(2)
    minimumSize: 0.1
    visible: bar.policy !== T.ScrollBar.AlwaysOff && bar.size < 1

    contentItem: Rectangle {
        implicitWidth: Style.px(4)
        implicitHeight: Style.px(4)
        radius: width / 2
        color: Kirigami.Theme.textColor
        opacity: !bar.shown ? 0 : bar.pressed ? 0.45 : bar.hovered ? 0.32 : 0.2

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
