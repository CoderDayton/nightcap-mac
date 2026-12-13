// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Flickable {
    id: page

    required property Backend backend
    property string pageId: ""
    property string title: ""
    property string subtitle: ""
    property string glyph: ""
    property RecordList cards: null
    readonly property int columnGap: Style.unit * 4
    // Two columns once each gets this much, scroll bar or not; narrow windows, as tiling desktops give, keep one.
    readonly property int columns: (page.width - Style.page * 2 - bar.width - page.columnGap) / 2 >= Style.px(500) ? 2 : 1
    readonly property int span: page.columns > 1 ? Style.content * 2 + page.columnGap : Style.content
    readonly property int gutter: Math.max(Style.page, (page.width - page.span) / 2)
    // The scroll bar sits over the page's right edge; the cards keep a full gutter clear of it.
    readonly property int rightGutter: bar.size < 1 ? Math.max(page.gutter, Style.page + bar.width) : page.gutter

    // A card and, when it opens a section, the heading above it. The board places both.
    component CardEntry: Item {
        id: entry

        required property int index
        required property string heading
        required property string cardId
        required property string kind
        required property string title
        required property string description
        required property SettingItem switchItem
        required property RecordList rows
        readonly property CardSlot slot: cardSlot
        readonly property Words label: headingLabel
        property real headingY: 0
        property real slotX: 0
        property real slotY: 0
        property real slotWidth: 0
        // Below zero, the card's own height.
        property real slotHeight: -1
        property bool splitRows: false

        Words {
            id: headingLabel

            visible: entry.heading !== ""
            x: Style.unit
            y: entry.headingY
            width: board.width - Style.unit
            text: entry.heading
            font.pixelSize: Style.px(16)
            font.weight: Font.DemiBold
            color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
            Accessible.role: Accessible.Heading
            onImplicitHeightChanged: board.queue()
        }
        CardSlot {
            id: cardSlot

            x: entry.slotX
            y: entry.slotY
            width: entry.slotWidth
            height: entry.slotHeight < 0 ? implicitHeight : entry.slotHeight
            backend: page.backend
            cardId: entry.cardId
            kind: entry.kind
            title: entry.title
            description: entry.description
            switchItem: entry.switchItem
            rows: entry.rows
            split: entry.splitRows
            onImplicitHeightChanged: board.queue()
        }
    }

    // The board places its cards after it gets its width, so a reveal waits for that layout.
    property var pendingReveal: null

    function reveal(cardId: string, key: string) {
        page.pendingReveal = {cardId, key}
        board.queue()
    }
    function showPending() {
        const wanted = page.pendingReveal
        if (wanted === null || board.width <= 0)
            return
        page.pendingReveal = null
        for (let index = 0; index < repeater.count; ++index) {
            const slot = (repeater.itemAt(index) as CardEntry)?.slot ?? null
            if (slot === null || slot.cardId !== wanted.cardId)
                continue
            const top = slot.mapToItem(column, 0, 0).y + column.y - Style.unit * 3
            // From the board's own height: the page's content height may not have caught up yet.
            const end = column.y + board.y + board.laidHeight + Style.unit * 2
            page.contentY = Math.max(0, Math.min(top, end - page.height))
            slot.flash(wanted.key)
            return
        }
    }

    onColumnsChanged: board.queue()
    contentWidth: page.width
    contentHeight: column.implicitHeight + Style.unit * 8
    boundsBehavior: Flickable.StopAtBounds
    clip: true

    QQC2.ScrollBar.vertical: Scroller {
        id: bar
    }

    Kirigami.WheelHandler {
        target: page
        onWheel: bar.poke()
    }

    ColumnLayout {
        id: column

        x: page.gutter
        y: Style.unit * 6
        width: page.width - page.gutter - page.rightGutter
        spacing: Style.unit * 4

        PageHeader {
            Layout.fillWidth: true
            Layout.bottomMargin: Style.unit * 2
            visible: page.subtitle !== ""
            glyph: page.glyph
            title: page.title
            subtitle: page.subtitle
        }

        // Sections run top to bottom, each opened by its heading. In two columns a section's cards are split
        // so the columns come out as even as they can, then the shorter one's last card grows to the same bottom.
        Item {
            id: board

            property real laidHeight: 0

            function queue() {
                Qt.callLater(board.relayout)
            }

            // Splits a section between two columns, keeping each column in page order. Returns which column
            // each card takes: the split whose column heights differ least, the first card on the left.
            function split(heights: list<real>): list<int> {
                const count = heights.length
                const gap = page.columnGap
                const sides = new Array(count).fill(0)
                if (count > 12) {
                    const tops = [0, 0]
                    for (let index = 0; index < count; ++index) {
                        sides[index] = tops[1] < tops[0] ? 1 : 0
                        tops[sides[index]] += heights[index] + gap
                    }
                    return sides
                }
                let best = 0
                let bestDiff = Infinity
                for (let mask = 0; mask < 1 << count; mask += 2) {
                    const sums = [-gap, -gap]
                    for (let index = 0; index < count; ++index)
                        sums[(mask >> index) & 1] += heights[index] + gap
                    if (mask === 0)
                        continue
                    const diff = Math.abs(sums[0] - sums[1])
                    if (diff < bestDiff - 0.5) {
                        bestDiff = diff
                        best = mask
                    }
                }
                for (let index = 0; index < count; ++index)
                    sides[index] = (best >> index) & 1
                return sides
            }

            // Places one section's cards from `top` and returns where the next entry starts.
            function place(section: list<Item>, top: real): real {
                const gap = page.columnGap
                const heights = section.map(entry => entry.slot.implicitHeight)
                // A section of one card takes the full width rather than leaving a column empty beside it, and
                // splits its own rows instead.
                if (page.columns === 1 || section.length === 1) {
                    let y = top
                    for (let index = 0; index < section.length; ++index) {
                        const entry = section[index]
                        entry.splitRows = page.columns > 1
                        entry.slotX = 0
                        entry.slotY = y
                        entry.slotWidth = board.width
                        entry.slotHeight = -1
                        y += heights[index] + gap
                    }
                    return y
                }
                const width = (board.width - gap) / 2
                const sides = board.split(heights)
                const lanes = [[], []]
                for (let index = 0; index < section.length; ++index)
                    lanes[sides[index]].push(index)
                const used = lanes.map(lane => lane.reduce((sum, index) => sum + heights[index], 0) + gap * (lane.length - 1))
                const bottom = Math.max(used[0], used[1])
                for (let side = 0; side < 2; ++side) {
                    const lane = lanes[side]
                    // The shorter column's last card grows to the same bottom line.
                    const stretch = bottom - used[side]
                    let y = top
                    for (let at = 0; at < lane.length; ++at) {
                        const entry = section[lane[at]]
                        const last = at === lane.length - 1
                        entry.splitRows = false
                        entry.slotX = side * (width + gap)
                        entry.slotY = y
                        entry.slotWidth = width
                        entry.slotHeight = last && stretch > 0.5 ? heights[lane[at]] + stretch : -1
                        y += heights[lane[at]] + gap
                    }
                }
                return top + bottom + gap
            }

            function relayout() {
                const entries = []
                for (let index = 0; index < repeater.count; ++index) {
                    const entry = repeater.itemAt(index) as CardEntry
                    if (entry !== null)
                        entries.push(entry)
                }
                let y = 0
                let first = 0
                while (first < entries.length) {
                    let end = first + 1
                    while (end < entries.length && entries[end].heading === "")
                        ++end
                    const opener = entries[first]
                    if (opener.heading !== "") {
                        if (first > 0)
                            y += Style.unit * 5
                        opener.headingY = y
                        y += opener.label.implicitHeight + Style.unit * 2.5
                    }
                    y = board.place(entries.slice(first, end), y)
                    first = end
                }
                board.laidHeight = Math.max(0, y - page.columnGap)
                page.showPending()
            }

            objectName: "cardBoard_" + page.pageId
            Layout.fillWidth: true
            implicitHeight: board.laidHeight
            onWidthChanged: board.queue()

            Repeater {
                id: repeater

                model: page.cards

                CardEntry {}

                onItemAdded: board.queue()
                onItemRemoved: board.queue()
            }
        }
    }
}
