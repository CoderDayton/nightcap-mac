// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Shapes
import org.kde.kirigami as Kirigami

// A soft accent glow that fades to nothing at its edge.
Shape {
    id: glow

    property real strength: 0.16

    preferredRendererType: Shape.CurveRenderer
    Accessible.ignored: true

    ShapePath {
        strokeWidth: -1
        fillGradient: RadialGradient {
            centerX: glow.width / 2
            centerY: glow.height / 2
            centerRadius: glow.width / 2
            focalX: centerX
            focalY: centerY
            GradientStop { position: 0; color: Qt.alpha(Kirigami.Theme.highlightColor, glow.strength) }
            GradientStop { position: 0.45; color: Qt.alpha(Kirigami.Theme.highlightColor, glow.strength * 0.45) }
            GradientStop { position: 1; color: Qt.alpha(Kirigami.Theme.highlightColor, 0) }
        }
        PathRectangle {
            width: glow.width
            height: glow.height
        }
    }
}
