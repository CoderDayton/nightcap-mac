// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import org.kde.kirigami as Kirigami

// Resize handles along a frameless window's border, each with its resize cursor, and a hairline outline so
// the window keeps an edge against a background of the same colour.
Item {
    id: edges

    // The window's corner rounding, for the outline.
    property real radius: 0
    readonly property int grip: Style.px(5)
    readonly property int corner: Style.px(10)

    Rectangle {
        anchors.fill: parent
        radius: edges.radius
        color: "transparent"
        border.width: 1
        border.color: Qt.alpha(Kirigami.Theme.textColor, Style.hairline)
    }

    Edge {
        x: edges.corner
        width: edges.width - edges.corner * 2
        height: edges.grip
        sides: Qt.TopEdge
        cursorShape: Qt.SizeVerCursor
    }
    Edge {
        x: edges.corner
        y: edges.height - height
        width: edges.width - edges.corner * 2
        height: edges.grip
        sides: Qt.BottomEdge
        cursorShape: Qt.SizeVerCursor
    }
    Edge {
        y: edges.corner
        width: edges.grip
        height: edges.height - edges.corner * 2
        sides: Qt.LeftEdge
        cursorShape: Qt.SizeHorCursor
    }
    Edge {
        x: edges.width - width
        y: edges.corner
        width: edges.grip
        height: edges.height - edges.corner * 2
        sides: Qt.RightEdge
        cursorShape: Qt.SizeHorCursor
    }
    Edge {
        width: edges.corner
        height: edges.corner
        sides: Qt.LeftEdge | Qt.TopEdge
        cursorShape: Qt.SizeFDiagCursor
    }
    Edge {
        x: edges.width - width
        y: edges.height - height
        width: edges.corner
        height: edges.corner
        sides: Qt.RightEdge | Qt.BottomEdge
        cursorShape: Qt.SizeFDiagCursor
    }
    Edge {
        x: edges.width - width
        width: edges.corner
        height: edges.corner
        sides: Qt.RightEdge | Qt.TopEdge
        cursorShape: Qt.SizeBDiagCursor
    }
    Edge {
        y: edges.height - height
        width: edges.corner
        height: edges.corner
        sides: Qt.LeftEdge | Qt.BottomEdge
        cursorShape: Qt.SizeBDiagCursor
    }

    component Edge: MouseArea {
        id: edge

        property int sides: 0

        hoverEnabled: true
        acceptedButtons: Qt.LeftButton
        onPressed: edge.Window.window?.startSystemResize(edge.sides)
    }
}
