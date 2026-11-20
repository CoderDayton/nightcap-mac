// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import org.kde.kirigami as Kirigami

GlyphImage {
    id: glyph

    property int size: 16

    color: Kirigami.Theme.textColor
    implicitWidth: glyph.size
    implicitHeight: glyph.size
    Accessible.ignored: true
}
