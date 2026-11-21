// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import org.kde.kirigami as Kirigami

GlyphImage {
    id: glyph

    property int size: 16

    color: Kirigami.Theme.textColor
    implicitWidth: Style.px(glyph.size)
    implicitHeight: Style.px(glyph.size)
    Accessible.ignored: true
}
