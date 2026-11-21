// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

CardSlice {
    id: row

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
    property bool folded: false
    readonly property var kinds: ({
            "toggle": toggleControl,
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
        Loader {
            Layout.alignment: Qt.AlignVCenter
            Layout.maximumWidth: row.width * 0.6
            sourceComponent: row.kinds[row.kind] ?? null
        }
    }

    Component {
        id: toggleControl

        Toggle {
            name: row.title
            detail: row.subtitle
            on: row.on
            onFlipped: on => row.fflags.setOn(row.key, on)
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

        PushButton {
            text: qsTr("Remove")
            tip: qsTr("Take %1 out of this preset").arg(row.title)
            onClicked: row.fflags.removeFlag(row.key)
        }
    }
}
