// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

CardSlice {
    required property string key
    required property string section
    required property string kind
    required property string title
    required property string subtitle
    required property var levels
    required property int level
    required property bool on
    required property real number
    required property real minimum
    required property real maximum
    required property real step
    required property string value
    required property bool changed
    property FFlagsController fflags: null
    property Desktop desktop: null
}
