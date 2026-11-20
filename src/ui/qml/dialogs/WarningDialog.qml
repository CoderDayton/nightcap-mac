// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

DialogFrame {
    id: dialog

    glyph: "person"
    accent: warningTone.Kirigami.Theme.neutralTextColor

    actions: [
        Item {
            id: warningTone

            Layout.fillWidth: true
        },
        PushButton {
            text: qsTr("Continue")
            primary: true
            focus: true
            tip: qsTr("Closes this message")
            onClicked: dialog.session.close()
        }
    ]
}
