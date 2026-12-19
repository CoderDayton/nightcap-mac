// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

Loader {
    required property string cardId
    required property string kind
    required property string title
    required property string description
    required property SettingItem switchItem
    required property RecordList rows
    property Backend backend: null
    // Set while the card spans both of the page's columns alone: its rows then go in two columns of their own.
    property bool split: false
}
