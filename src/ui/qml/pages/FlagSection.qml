// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

Item {
    id: head

    required property string section
    property bool own: false
    property bool alone: false
    property string note: ""
    signal addRequested

    implicitHeight: slice.height + Style.unit * 3

    CardSlice {
        id: slice

        y: Style.unit * 3
        width: head.width
        height: column.implicitHeight
        first: true
        last: head.alone
        Accessible.role: Accessible.Heading
        Accessible.name: head.section

        ColumnLayout {
            id: column

            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: Style.card
            anchors.rightMargin: Style.card
            spacing: 0

            RowLayout {
                Layout.fillWidth: true
                Layout.minimumHeight: 42
                spacing: Style.unit * 2

                Words {
                    Layout.fillWidth: true
                    text: head.section
                    font.pixelSize: Style.textHeading
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }
                PushButton {
                    visible: head.own
                    text: qsTr("Add flag")
                    tip: qsTr("Add a flag by its name")
                    onClicked: head.addRequested()
                }
            }
            NoteLabel {
                Layout.bottomMargin: Style.unit * 3
                visible: head.note !== ""
                text: head.note
            }
        }
    }
}
