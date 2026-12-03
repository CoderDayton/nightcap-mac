// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick

SettingsCard {
    id: card

    Component.onCompleted: card.backend.gpus.refresh()

    headerItems: PushButton {
        text: qsTr("Refresh")
        tip: qsTr("Looks again for the GPUs Nightcap can draw on")
        enabled: !card.backend.gpus.busy
        onClicked: card.backend.gpus.refresh()
    }

    lead: MessageLine {
        visible: card.backend.gpus.note !== ""
        text: card.backend.gpus.note
        tone: "info"
    }
}
