// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

Words {
    Layout.fillWidth: true
    font.pixelSize: Style.textSmall
    opacity: Style.muted
    elide: Text.ElideRight
    wrapMode: Text.Wrap
    maximumLineCount: 2
}
