// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import org.kde.kirigami as Kirigami

Item {
    id: slice

    property bool first: false
    property bool last: false
    property bool divided: !slice.first

    clip: true

    Rectangle {
        y: slice.first ? 0 : -Style.radius
        width: slice.width
        height: slice.height + (slice.first ? 0 : Style.radius) + (slice.last ? 0 : Style.radius)
        radius: Style.radius
        color: Qt.alpha(Kirigami.Theme.textColor, Style.fill)
        border.width: 1
        border.color: Qt.alpha(Kirigami.Theme.textColor, Style.hairline)
    }
    Rectangle {
        x: Style.card
        width: slice.width - Style.card * 2
        height: 1
        visible: slice.divided
        color: Qt.alpha(Kirigami.Theme.textColor, Style.hairline)
    }
}
