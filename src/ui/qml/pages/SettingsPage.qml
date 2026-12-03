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
    property string title: ""
    property string subtitle: ""
    property string glyph: ""
    property RecordList cards: null
    readonly property int gutter: Math.max(Style.page, (page.width - Style.content) / 2)
    // The scroll bar sits over the page's right edge; the cards keep a full gutter clear of it.
    readonly property int rightGutter: bar.size < 1 ? Math.max(page.gutter, Style.page + bar.width) : page.gutter

    component CardEntry: ColumnLayout {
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

        Layout.fillWidth: true
        spacing: Style.unit * 2.5

        Words {
            visible: entry.heading !== ""
            Layout.fillWidth: true
            Layout.topMargin: entry.index > 0 ? Style.unit * 5 : 0
            Layout.leftMargin: Style.unit
            text: entry.heading.toUpperCase()
            font.pixelSize: Style.px(16)
            font.weight: Font.DemiBold
            font.letterSpacing: 0.6
            color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
            Accessible.role: Accessible.Heading
        }
        CardSlot {
            id: cardSlot

            backend: page.backend
            cardId: entry.cardId
            kind: entry.kind
            title: entry.title
            description: entry.description
            switchItem: entry.switchItem
            rows: entry.rows
        }
    }

    function reveal(cardId: string, key: string) {
        for (let index = 0; index < repeater.count; ++index) {
            const slot = (repeater.itemAt(index) as CardEntry)?.slot ?? null
            if (slot === null || slot.cardId !== cardId)
                continue
            const top = slot.mapToItem(column, 0, 0).y + column.y - Style.unit * 3
            page.contentY = Math.max(0, Math.min(top, page.contentHeight - page.height))
            slot.flash(key)
            return
        }
    }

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

        Repeater {
            id: repeater

            model: page.cards

            CardEntry {}
        }
    }
}
