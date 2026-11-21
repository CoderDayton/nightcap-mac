// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

Item {
    id: page

    required property Backend backend
    property string title: ""
    property string subtitle: ""
    readonly property FFlagsController fflags: page.backend.fflags
    readonly property bool empty: page.fflags.ready && page.fflags.flags.count === 0
    readonly property int gutter: Math.max(Style.page, (page.width - Style.content) / 2)

    function show(key: string) {
        page.fflags.filter = "all"
        page.fflags.query = key
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        ColumnLayout {
            Layout.fillWidth: true
            Layout.topMargin: Style.unit * 4
            Layout.leftMargin: page.gutter
            Layout.rightMargin: page.gutter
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
        FlagsBar {
            id: bar

            Layout.fillWidth: true
            Layout.topMargin: Style.unit * 4
            Layout.leftMargin: page.gutter
            Layout.rightMargin: page.gutter
            Layout.bottomMargin: Style.unit
            fflags: page.fflags
            onNameRequested: mode => nameSheet.ask(mode)
            onDeleteRequested: deleteAsk.open()
        }
        FlagsNotices {
            Layout.fillWidth: true
            Layout.leftMargin: page.gutter
            Layout.rightMargin: page.gutter
            fflags: page.fflags
            onTextRequested: textSheet.open()
        }
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            FlagsList {
                anchors.fill: parent
                anchors.leftMargin: page.gutter - Style.page
                anchors.rightMargin: page.gutter - Style.page
                visible: page.fflags.ready
                fflags: page.fflags
                desktop: page.backend.desktop
                onAddRequested: flagSheet.open()
                onTextRequested: textSheet.open()
            }
            EmptyState {
                anchors.centerIn: parent
                width: Math.min(360, parent.width - Style.page * 2)
                visible: page.empty && (page.fflags.narrowed || page.fflags.preset === "")
                glyph: page.fflags.narrowed ? "search" : "flag"
                heading: page.fflags.narrowed ? qsTr("No Results") : qsTr("No Flags Yet")
                text: page.fflags.narrowed ? qsTr("No flag matches. Try another word, or show all flags.")
                    : qsTr("Make a preset to start changing flags.")
                actionText: page.fflags.narrowed ? qsTr("Show all flags") : qsTr("New preset")
                onTriggered: {
                    if (!page.fflags.narrowed)
                        return nameSheet.ask("new")
                    page.fflags.query = ""
                    page.fflags.filter = "all"
                }
            }
        }
        FooterBar {
            Layout.fillWidth: true
            visible: page.fflags.dirty || page.fflags.busy
            text: page.fflags.busy ? qsTr("Saving…") : page.fflags.summary
            busy: page.fflags.busy

            PushButton {
                text: qsTr("Discard")
                tip: qsTr("Drop the changes you have not saved")
                enabled: !page.fflags.busy
                onClicked: page.fflags.discard()
            }
            PushButton {
                text: qsTr("Save preset")
                tip: qsTr("Roblox uses the flags the next time it starts")
                primary: true
                enabled: !page.fflags.busy
                onClicked: page.fflags.save()
            }
        }
    }

    NameSheet {
        id: nameSheet

        objectName: "nameSheet"
        fflags: page.fflags
    }
    FlagSheet {
        id: flagSheet

        fflags: page.fflags
    }
    TextSheet {
        id: textSheet

        objectName: "textSheet"
        fflags: page.fflags
    }
    Ask {
        id: deleteAsk

        heading: qsTr("Delete “%1”?").arg(page.fflags.preset)
        text: qsTr("The preset and its flags are gone once you save.")
        acceptText: qsTr("Delete")
        destructive: true
        onAccepted: page.fflags.removePreset()
    }
}
