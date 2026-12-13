// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

Card {
    id: card

    required property CardSlotBase owner
    readonly property Backend backend: card.owner.backend
    property list<string> hiddenKeys: []
    property alias lead: lead.data
    property alias trail: trail.data
    property bool explainsBlock: true

    function flash(key: string): bool {
        // No key reveals the card alone; rows the card draws without a key would match "".
        if (key === "")
            return false
        for (let index = 0; index < repeater.count; ++index) {
            const row = repeater.itemAt(index) as LayoutRow
            if (row !== null && card.hiddenKeys.indexOf(row.keys[0]) < 0 && row.keys.indexOf(key) >= 0) {
                row.flash()
                return true
            }
        }
        // A hidden layout row may be drawn by the card itself, in lead or trail: a SettingRow, or any item with a
        // rowKey and a flash().
        for (const child of [...lead.children, ...trail.children]) {
            if (child["rowKey"] === key && child["flash"] instanceof Function) {
                child["flash"]()
                return true
            }
        }
        return false
    }

    cardId: card.owner.cardId
    title: card.owner.title
    subtitle: card.owner.description
    switchItem: card.owner.switchItem

    MessageLine {
        visible: card.explainsBlock && card.blocked !== ""
        text: card.blocked
        tone: "warn"
    }
    ColumnLayout {
        id: lead

        Layout.fillWidth: true
        spacing: 0
    }
    Repeater {
        id: repeater

        model: card.owner.rows

        LayoutRow {
            visible: card.hiddenKeys.indexOf(keys[0]) < 0
        }
    }
    ColumnLayout {
        id: trail

        Layout.fillWidth: true
        spacing: 0
    }
}
