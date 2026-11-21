// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick

SettingsCard {
    id: card

    explainsBlock: false
    Component.onCompleted: card.backend.fleasion.poll()

    headerItems: Chip {
        visible: text !== ""
        text: card.backend.fleasion.text
        tone: card.backend.fleasion.tone
        dot: card.backend.fleasion.tone !== "plain"
    }

    lead: MessageLine {
        visible: card.blocked !== ""
        text: card.blocked
        tone: "warn"
        actionText: card.backend.fleasion.blocked ? qsTr("Switch to Fleasion's proxy") : ""
        onTriggered: card.backend.fleasion.adopt()
    }
}
