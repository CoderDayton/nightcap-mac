// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami

ListView {
    id: list

    required property FFlagsController fflags
    required property Desktop desktop
    property var folded: ({})
    readonly property bool folding: !list.fflags.narrowed
    readonly property int span: list.width - Style.page * 2
    signal addRequested
    signal textRequested

    function fold(section: string) {
        const next = Object.assign({}, list.folded)
        next[section] = next[section] !== true
        list.folded = next
    }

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
    QQC2.ScrollBar.vertical: Scroller {
        id: bar
    }

    Kirigami.WheelHandler {
        target: list
        onWheel: bar.poke()
    }

    header: FlagSection {
        width: list.span
        visible: !list.fflags.ownShown && !list.fflags.narrowed && list.fflags.preset !== ""
        height: visible ? implicitHeight : 0
        section: list.fflags.ownSection
        own: true
        alone: true
        note: qsTr("Flags you add by name show here.")
        onAddRequested: list.addRequested()
        onTextRequested: list.textRequested()
    }

    section.delegate: FlagSection {
        width: list.span
        own: section === list.fflags.ownSection
        foldable: list.folding
        folded: list.folding && list.folded[section] === true
        onAddRequested: list.addRequested()
        onTextRequested: list.textRequested()
        onToggled: list.fold(section)
    }

    delegate: FlagRow {
        id: flag

        width: list.span
        fflags: list.fflags
        desktop: list.desktop
        folded: list.folding && list.folded[flag.section] === true
    }
}
