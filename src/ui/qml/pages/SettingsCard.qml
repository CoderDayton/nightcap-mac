// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Card {
    id: card

    required property CardSlotBase owner
    readonly property Backend backend: card.owner.backend
    property list<string> hiddenKeys: []
    // Leaves out rows whose setting does nothing right now, rather than greying them.
    property bool hidesInactive: false
    // Sliders' lowest points by key, where they sit above the setting's own.
    property var floors: ({})
    property alias lead: lead.data
    property alias trail: trail.data
    property bool explainsBlock: true

    function shows(row: LayoutRow): bool {
        return card.hiddenKeys.indexOf(row.keys[0]) < 0 && (!card.hidesInactive || row.item === null || row.item.active)
    }
    function flash(key: string): bool {
        // No key reveals the card alone; rows the card draws without a key would match "".
        if (key === "")
            return false
        for (let index = 0; index < repeater.count; ++index) {
            const row = repeater.itemAt(index) as LayoutRow
            if (row !== null && card.shows(row) && row.keys.indexOf(key) >= 0) {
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

        visible: lead.children.length > 0
        Layout.fillWidth: true
        spacing: 0
        onImplicitHeightChanged: rowArea.queue()
    }
    // The rows, one under another; in a split card, two columns opened at the subheading nearest the middle, or
    // halfway down a card without one. Placed by row count, so the split never moves as heights settle.
    Item {
        id: rowArea

        readonly property bool split: card.owner.split
        readonly property real gap: Style.card * 2
        property real laidHeight: 0
        property bool laidSplit: false

        visible: repeater.count > 0
        function queue() {
            Qt.callLater(rowArea.relayout)
        }
        function relayout() {
            const rows = []
            for (let index = 0; index < repeater.count; ++index) {
                const row = repeater.itemAt(index) as LayoutRow
                if (row !== null && row.visible)
                    rows.push(row)
            }
            let opener = -1
            if (rowArea.split && rows.length >= 3) {
                let nearest = Infinity
                for (let index = 1; index < rows.length; ++index) {
                    const off = Math.abs(index - rows.length / 2)
                    if (rows[index].section !== "" && off < nearest) {
                        nearest = off
                        opener = index
                    }
                }
                if (opener < 0)
                    opener = Math.ceil(rows.length / 2)
            }
            const half = (rowArea.width - rowArea.gap) / 2
            const tops = [0, 0]
            for (let index = 0; index < rows.length; ++index) {
                const row = rows[index]
                const side = opener > 0 && index >= opener ? 1 : 0
                row.opensColumn = index === opener
                row.under = lead.implicitHeight > 0 && (index === 0 || index === opener)
                row.x = side * (half + rowArea.gap)
                row.y = tops[side]
                row.width = opener > 0 ? half : rowArea.width
                tops[side] += row.implicitHeight
            }
            rowArea.laidSplit = opener > 0
            rowArea.laidHeight = Math.max(tops[0], tops[1])
            const below = [...trail.children].find(child => child instanceof SettingRow) as SettingRow
            if (below)
                below.under = rows.length > 0 || lead.implicitHeight > 0
        }

        Layout.fillWidth: true
        implicitHeight: rowArea.laidHeight
        onWidthChanged: rowArea.queue()
        onSplitChanged: rowArea.queue()

        Rectangle {
            visible: rowArea.laidSplit
            x: Math.round((rowArea.width - 1) / 2)
            y: Style.unit * 2
            width: 1
            height: Math.max(0, rowArea.laidHeight - Style.unit * 4)
            color: Qt.alpha(Kirigami.Theme.textColor, Style.divider)
        }
        Repeater {
            id: repeater

            model: card.owner.rows

            LayoutRow {
                id: layoutRow

                visible: card.shows(layoutRow)
                floors: card.floors
                quietReason: !card.on
                onImplicitHeightChanged: rowArea.queue()
                onVisibleChanged: rowArea.queue()
            }

            onItemAdded: rowArea.queue()
            onItemRemoved: rowArea.queue()
        }
    }
    ColumnLayout {
        id: trail

        visible: trail.children.length > 0
        Layout.fillWidth: true
        spacing: 0
    }
}
