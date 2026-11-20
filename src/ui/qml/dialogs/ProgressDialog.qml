// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

DialogFrame {
    id: dialog

    glyph: "download"
    role: "status"
    accent: bar.Kirigami.Theme.highlightColor

    Meter {
        id: bar

        Layout.fillWidth: true
        Layout.topMargin: Style.unit
        percent: dialog.session.percent
        name: qsTr("Update progress")
        detail: dialog.session.body
    }

    actions: [
        Item {
            Layout.fillWidth: true
            implicitHeight: Style.unit
        }
    ]
}
