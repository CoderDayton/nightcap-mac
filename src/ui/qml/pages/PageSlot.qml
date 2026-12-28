// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick

Loader {
    id: slot

    required property string pageId
    required property string title
    required property string subtitle
    required property string glyph
    required property string kind
    required property RecordList cards
    required property string studioSubtitle
    required property RecordList studioCards
    property bool studio: false
    required property int index
    property Backend backend: null
    property int current: 0
    property bool visited: false
    readonly property bool showing: slot.current === slot.index

    function reveal(cardId: string, key: string) {
        slot.visited = true
        const settings = slot.item as SettingsPage
        if (settings !== null)
            settings.reveal(cardId, key)
        const flags = slot.item as FlagsPage
        if (flags !== null)
            flags.show(key)
    }

    onShowingChanged: {
        if (slot.showing)
            slot.visited = true
    }
    Component.onCompleted: slot.visited = slot.showing
    active: slot.visited
    sourceComponent: slot.kind === "flags" ? flagsPage : settingsPage

    Component {
        id: flagsPage

        FlagsPage {
            backend: slot.backend
            title: slot.title
            subtitle: slot.subtitle
            glyph: slot.glyph
        }
    }
    Component {
        id: settingsPage

        SettingsPage {
            backend: slot.backend
            pageId: slot.pageId
            title: slot.title
            subtitle: slot.studio ? slot.studioSubtitle : slot.subtitle
            glyph: slot.glyph
            cards: slot.studio ? slot.studioCards : slot.cards
        }
    }
}
