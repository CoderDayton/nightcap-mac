// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma Singleton
import QtQuick
import org.kde.kirigami as Kirigami

QtObject {
    readonly property int unit: 4
    readonly property int radius: 8
    readonly property int radiusSmall: 6
    readonly property int control: 30
    readonly property int row: 38
    readonly property int label: 132
    readonly property int skyTile: 120
    readonly property int page: 20
    readonly property int card: 14
    readonly property int compactWidth: 560
    readonly property int textSmall: 12
    readonly property int textBody: 13
    readonly property int textHeading: 14
    readonly property int textTitle: 17
    readonly property int fast: Kirigami.Units.shortDuration > 0 ? 120 : 0
    readonly property int normal: Kirigami.Units.longDuration > 0 ? 200 : 0
    readonly property int statusSeconds: 6
    readonly property real hairline: 0.16
    readonly property real fill: 0.05
    readonly property real hover: 0.09
    readonly property real tint: 0.16
    readonly property real muted: 0.68
    readonly property real dim: 0.5
}
