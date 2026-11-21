// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma Singleton
import QtQuick
import org.kde.kirigami as Kirigami

QtObject {
    readonly property font desktopFont: Kirigami.Theme.defaultFont
    readonly property real fontPoints: desktopFont.pointSize > 0 ? desktopFont.pointSize : desktopFont.pixelSize * 0.75
    readonly property real scale: Math.min(1.5, Math.max(1, 1 + (fontPoints - 10) / 20))
    readonly property int unit: 4
    readonly property int radius: 8
    readonly property int radiusSmall: 6
    readonly property int control: px(30)
    readonly property int row: px(38)
    readonly property int label: px(132)
    readonly property int skyTile: px(120)
    readonly property int page: 20
    readonly property int card: 14
    readonly property int content: px(860)
    readonly property int compactWidth: px(560)
    readonly property int textSmall: px(12)
    readonly property int textBody: px(13)
    readonly property int textHeading: px(14)
    readonly property int textSheet: px(15)
    readonly property int textTitle: px(17)
    readonly property int fast: Kirigami.Units.shortDuration > 0 ? 120 : 0
    readonly property int normal: Kirigami.Units.longDuration > 0 ? 200 : 0
    readonly property int statusSeconds: 6
    readonly property real hairline: 0.16
    readonly property real fill: 0.05
    readonly property real hover: 0.09
    readonly property real tint: 0.16
    readonly property real muted: 0.68
    readonly property real dim: 0.5

    function px(size: real): int {
        return Math.round(size * scale)
    }
}
