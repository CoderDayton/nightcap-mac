// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2

ListView {
    id: list

    required property FFlagsController fflags
    required property Desktop desktop
    signal addRequested

    clip: true
    model: list.fflags.flags
    boundsBehavior: Flickable.StopAtBounds
    reuseItems: true
    cacheBuffer: 400
    leftMargin: Style.page
    rightMargin: Style.page
    bottomMargin: Style.page
    section.property: "section"
    Accessible.role: Accessible.List
    Accessible.name: qsTr("Flags")
    QQC2.ScrollBar.vertical: QQC2.ScrollBar {}

    section.delegate: FlagSection {
        width: list.width - Style.page * 2
        own: section === list.fflags.ownSection
        onAddRequested: list.addRequested()
    }

    delegate: FlagRow {
        width: list.width - Style.page * 2
        fflags: list.fflags
        desktop: list.desktop
    }

    footer: FlagSection {
        width: list.width - Style.page * 2
        visible: !list.fflags.ownShown && !list.fflags.narrowed && list.fflags.preset !== ""
        height: visible ? implicitHeight : 0
        section: list.fflags.ownSection
        own: true
        alone: true
        note: qsTr("Flags you add by name show here.")
        onAddRequested: list.addRequested()
    }
}
