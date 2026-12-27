// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// Studio's side: the user's experiences or a group's, then recent place files, three to a row.
Flickable {
    id: page

    required property Backend backend
    readonly property ExperiencesController experiences: page.backend.experiences
    readonly property StudioController studio: page.backend.studio
    // Wider than the settings pages: here the pictures are the content.
    readonly property int gutter: Math.max(Style.page, (page.width - Style.px(1120)) / 2)
    readonly property bool windowActive: page.Window.active
    readonly property int gap: Style.unit * 3
    // Two to a row where three would be too narrow for a name beside Launch.
    readonly property int columns: column.width >= Style.px(660) ? 3 : 2
    readonly property int cardWidth: Math.floor((column.width - page.gap * (page.columns - 1)) / page.columns)
    readonly property bool blocked: page.studio.installed === "" || page.studio.starting
        || page.studio.updates.downloading

    // Studio and Roblox change the lists behind the launcher's back, so they're read again on every return.
    onVisibleChanged: {
        if (page.visible)
            page.experiences.refresh()
    }
    onWindowActiveChanged: {
        if (page.visible && page.windowActive)
            page.experiences.refresh()
    }

    contentWidth: width
    contentHeight: column.implicitHeight + Style.page * 2
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    QQC2.ScrollBar.vertical: Scroller {}

    component Heading: Words {
        Layout.fillWidth: true
        Layout.topMargin: Style.unit
        font.pixelSize: Style.textHeading
        font.weight: Font.DemiBold
        Accessible.role: Accessible.Heading
    }

    component Grid: Flow {
        id: grid

        required property RecordList records
        // Why Launch is off for these, or empty.
        property string closedTip: ""
        property bool inspectable: false

        Layout.fillWidth: true
        visible: grid.records.count > 0
        spacing: page.gap

        Repeater {
            model: grid.records

            ExperienceCard {
                id: entry

                required property string key
                required property bool openable
                required name
                required detail
                required badge
                required stats
                required note
                required thumbnail
                required thumbnailLoading

                width: page.cardWidth
                busy: page.blocked || !entry.openable || grid.closedTip !== ""
                tip: grid.closedTip
                inspectable: grid.inspectable
                onLaunched: page.experiences.open(entry.key)
                onInspected: sheet.show(page.experiences.details(entry.key))
            }
        }
    }

    ColumnLayout {
        id: column

        x: page.gutter
        y: Style.page
        width: page.width - page.gutter * 2
        spacing: page.gap

        RowLayout {
            Layout.fillWidth: true
            Layout.bottomMargin: Style.unit * 2
            spacing: Style.unit * 3

            PageHeader {
                Layout.fillWidth: true
                glyph: "game"
                title: qsTr("Experiences")
                subtitle: qsTr("Yours, your groups', and your recent files")
            }
            QQC2.BusyIndicator {
                Layout.preferredWidth: 18
                Layout.preferredHeight: 18
                visible: page.experiences.loading
                running: page.experiences.loading
            }
            Combo {
                objectName: "experienceOwner"
                visible: page.experiences.owners.length > 0
                name: qsTr("Whose experiences")
                options: page.experiences.owners
                current: page.experiences.owner
                onPicked: value => page.experiences.choose(value)
            }
        }
        MessageLine {
            objectName: "closeStudioNote"
            visible: page.studio.running && page.experiences.games.count > 0
            Layout.fillWidth: true
            text: qsTr("Close Studio to launch a published experience.")
            tone: "info"
        }
        MessageLine {
            objectName: "experiencesSignedOut"
            visible: page.experiences.signedOut
            Layout.fillWidth: true
            text: qsTr("Sign in to Studio to see your experiences here.")
            tone: "info"
        }
        MessageLine {
            visible: page.experiences.error !== ""
            Layout.fillWidth: true
            text: qsTr("Couldn't load your experiences: %1").arg(page.experiences.error)
            tone: "bad"
        }
        NoteLabel {
            objectName: "noExperiences"
            visible: page.experiences.listed && !page.experiences.loading && page.experiences.games.count === 0
            text: qsTr("No experiences here yet")
        }
        Grid {
            id: publishedGrid

            objectName: "publishedGrid"
            records: page.experiences.games
            closedTip: page.studio.running ? qsTr("Close Studio first") : ""
            inspectable: true
        }
        Heading {
            visible: fileGrid.visible
            text: qsTr("On this computer")
        }
        Grid {
            id: fileGrid

            objectName: "fileGrid"
            records: page.experiences.files
        }
    }

    ExperienceSheet {
        id: sheet

        objectName: "experienceSheet"
        desktop: page.backend.desktop
        blocked: page.blocked || page.studio.running
        tip: page.studio.running ? qsTr("Close Studio first") : ""
        onLaunched: key => page.experiences.open(key)
    }
}
