// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

ColumnLayout {
    id: notices

    required property FFlagsController fflags
    signal textRequested

    spacing: Style.unit * 1.5
    visible: notices.fflags.problem !== "" || notices.fflags.textFault !== "" || notices.fflags.changedOnDisk
        || notices.fflags.error !== ""

    MessageLine {
        visible: notices.fflags.problem !== ""
        text: notices.fflags.problem
        tone: "bad"
        actionText: qsTr("Try again")
        onTriggered: notices.fflags.load()
    }
    MessageLine {
        visible: notices.fflags.textFault !== ""
        text: notices.fflags.textFault
        tone: "warn"
        actionText: qsTr("Edit as text")
        onTriggered: notices.textRequested()
    }
    MessageLine {
        visible: notices.fflags.changedOnDisk
        text: qsTr("Your flags were changed outside Settings. Saving replaces that change.")
        tone: "warn"
        actionText: qsTr("Load the new flags")
        onTriggered: notices.fflags.load()
    }
    MessageLine {
        visible: notices.fflags.error !== ""
        text: notices.fflags.error
        tone: "bad"
        dismissible: true
        onDismissed: notices.fflags.dismiss()
    }
}
