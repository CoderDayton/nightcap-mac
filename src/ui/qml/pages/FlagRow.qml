// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

FlagRowBase {
    id: row

    property bool folded: false
    readonly property var kinds: ({
            "levels": levelsControl,
            "number": numberControl,
            "custom": customControl,
            "removed": removedControl
        })

    last: row.ListView.nextSection !== row.section
    visible: !row.folded
    implicitHeight: row.folded ? 0 : Math.max(Style.row + Style.unit * 2, line.implicitHeight + Style.unit * 4)
    Accessible.role: Accessible.ListItem
    Accessible.name: row.title
    Accessible.description: row.subtitle

    RowLayout {
        id: line

        anchors.fill: parent
        anchors.leftMargin: Style.card
        anchors.rightMargin: Style.card
        spacing: Style.unit * 3

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 1

            RowLayout {
                Layout.fillWidth: true
                spacing: Style.unit * 2

                Words {
                    Layout.fillWidth: true
                    Layout.maximumWidth: Math.ceil(implicitWidth)
                    text: row.title
                    font.family: "monospace"
                    elide: Text.ElideMiddle
                }
                Chip {
                    visible: row.changed
                    text: qsTr("changed")
                    tone: "accent"
                }
                Item {
                    Layout.fillWidth: true
                }
            }
            NoteLabel {
                visible: row.subtitle !== ""
                text: row.subtitle
            }
        }
        // A flag of your own has a menu, ahead of the columns so they stay in line.
        PushButton {
            id: more

            visible: row.kind === "custom"
            Layout.alignment: Qt.AlignVCenter
            quiet: true
            glyph: "more"
            tip: qsTr("More for %1").arg(row.title)
            onClicked: menu.open()

            ActionMenu {
                id: menu

                name: more.tip

                MenuEntry {
                    text: qsTr("Copy name")
                    onChosen: row.desktop.copy(row.key)
                }
                MenuEntry {
                    danger: true
                    text: qsTr("Remove")
                    onChosen: row.fflags.removeFlag(row.key)
                }
            }
        }
        // The switch that sends the flag, then its value; whichever comes last sits at the edge, so no row
        // leaves a gap. Values share one width so they line up down the list.
        Toggle {
            visible: row.kind === "toggle" || row.kind === "number" || row.kind === "custom"
            Layout.alignment: Qt.AlignVCenter
            name: row.kind === "toggle" ? row.title : qsTr("Send %1").arg(row.title)
            detail: row.kind === "toggle" ? row.subtitle : qsTr("Off leaves this to Roblox")
            on: row.on
            onFlipped: on => row.fflags.setOn(row.key, on)
        }
        Loader {
            visible: item !== null
            Layout.alignment: Qt.AlignVCenter
            Layout.preferredWidth: Style.px(160)
            sourceComponent: row.kinds[row.kind] ?? null
        }
    }
    Component {
        id: levelsControl

        Combo {
            name: row.title
            detail: row.subtitle
            options: row.levels
            current: String(row.level)
            onPicked: value => row.fflags.setLevel(row.key, Number(value))
        }
    }
    Component {
        id: numberControl

        FlagNumber {
            flag: row
        }
    }
    Component {
        id: customControl

        FlagValue {
            flag: row
        }
    }
    Component {
        id: removedControl

        RowLayout {
            Item {
                Layout.fillWidth: true
            }
            PushButton {
                text: qsTr("Remove")
                tip: qsTr("Take %1 out of this preset").arg(row.title)
                onClicked: row.fflags.removeFlag(row.key)
            }
        }
    }
}
