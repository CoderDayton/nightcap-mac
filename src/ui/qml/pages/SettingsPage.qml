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
    property RecordList cards: null
    readonly property int gutter: Math.max(Style.page, (page.width - Style.content) / 2)

    function reveal(cardId: string, key: string) {
        for (let index = 0; index < repeater.count; ++index) {
            const slot = repeater.itemAt(index) as CardSlot
            if (slot === null || slot.cardId !== cardId)
                continue
            const top = slot.y + column.y - Style.unit * 3
            page.contentY = Math.max(0, Math.min(top, page.contentHeight - page.height))
            slot.flash(key)
            return
        }
    }

    contentWidth: page.width
    contentHeight: column.implicitHeight + Style.unit * 8
    boundsBehavior: Flickable.StopAtBounds
    clip: true

    QQC2.ScrollBar.vertical: QQC2.ScrollBar {}

    Kirigami.WheelHandler {
        target: page
    }

    ColumnLayout {
        id: column

        x: page.gutter
        y: Style.unit * 4
        width: page.width - page.gutter * 2
        spacing: Style.unit * 3

        ColumnLayout {
            Layout.fillWidth: true
            Layout.bottomMargin: Style.unit
            visible: page.subtitle !== ""
            spacing: 2

            Words {
                text: page.title
                font.pixelSize: Style.textTitle
                font.weight: Font.Bold
                Accessible.role: Accessible.Heading
            }
            Words {
                Layout.fillWidth: true
                text: page.subtitle
                font.pixelSize: Style.textBody
                opacity: Style.muted
                wrapMode: Text.Wrap
            }
        }

        Repeater {
            id: repeater

            model: page.cards

            CardSlot {
                backend: page.backend
            }
        }
    }
}
