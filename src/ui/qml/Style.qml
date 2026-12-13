// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma Singleton
import QtQuick
import org.kde.kirigami as Kirigami

QtObject {
    readonly property font desktopFont: Kirigami.Theme.defaultFont
    readonly property real fontPoints: desktopFont.pointSize > 0 ? desktopFont.pointSize : desktopFont.pixelSize * 0.75
    // launcher.text_size over 100, set by Main.
    property real textSize: 1
    readonly property real scale: Math.min(1.5, Math.max(1, 1 + (fontPoints - 10) / 20)) * Math.min(1.6, Math.max(0.8, textSize))
    readonly property int unit: 4
    readonly property int radius: 8
    readonly property int radiusSmall: 6
    readonly property int control: px(30)
    readonly property int row: px(42)
    readonly property int label: px(184)
    // Every row's control takes this width, so control edges and hints line up.
    readonly property int field: px(200)
    readonly property int page: 24
    readonly property int card: 18
    readonly property int content: px(860)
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
    // Set while a background picture lies under the window: cards then carry the window color themselves, at
    // `surface` opacity, a little more solid than the page so they read as they do over the plain window.
    property bool overPicture: false
    property real surface: 1
    // launcher.glass and its strengths, set by the window. Cards then draw as a sheet on the window's glass, at the
    // window's own opacity.
    property string glass: "off"
    property real glassTint: 0.6
    property real glassEdge: 0.5
    property real windowFill: 1
    readonly property real hover: 0.09
    readonly property real tint: 0.16
    readonly property real muted: 0.68
    readonly property real dim: 0.6
    // The accent for text and icons: its lightness moves away from the
    // background, hue kept, until it reaches 7:1 contrast, so a dark accent on
    // a dark theme stays bright.
    readonly property color accentInk: {
        const accent = Kirigami.Theme.highlightColor
        const back = Kirigami.Theme.backgroundColor
        const lighten = luminance(back) < 0.18
        for (let step = 0; step <= 50; ++step) {
            const lightness = Math.max(0, Math.min(1, accent.hslLightness + (lighten ? step : -step) * 0.02))
            const ink = Qt.hsla(accent.hslHue, accent.hslSaturation, lightness, 1)
            if (contrast(ink, back) >= 7)
                return ink
        }
        return Kirigami.Theme.textColor
    }

    function luminance(color: color): real {
        const linear = value => value <= 0.03928 ? value / 12.92 : Math.pow((value + 0.055) / 1.055, 2.4)
        return 0.2126 * linear(color.r) + 0.7152 * linear(color.g) + 0.0722 * linear(color.b)
    }
    function contrast(a: color, b: color): real {
        const la = luminance(a)
        const lb = luminance(b)
        return (Math.max(la, lb) + 0.05) / (Math.min(la, lb) + 0.05)
    }

    function px(size: real): int {
        return Math.round(size * scale)
    }
}
