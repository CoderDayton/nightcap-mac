// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick

SettingsCard {
    id: card

    Component.onCompleted: card.backend.audio.refresh()

    headerItems: PushButton {
        text: qsTr("Refresh")
        tip: qsTr("Looks again for the audio devices that are plugged in")
        enabled: !card.backend.audio.busy
        onClicked: card.backend.audio.refresh()
    }

    lead: MessageLine {
        visible: card.backend.audio.note !== ""
        text: card.backend.audio.note
        tone: "info"
    }
}
