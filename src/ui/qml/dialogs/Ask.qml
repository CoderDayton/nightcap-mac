// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

Sheet {
    id: ask

    property string text: ""
    property string acceptText: qsTr("OK")
    property string rejectText: qsTr("Cancel")
    property string otherText: ""
    property bool destructive: false
    signal accepted
    signal otherChosen

    onOpened: reject.forceActiveFocus()

    Words {
        Layout.fillWidth: true
        text: ask.text
        wrapMode: Text.Wrap
        lineHeight: 1.25
        opacity: 0.85
    }
    RowLayout {
        Layout.fillWidth: true
        Layout.topMargin: Style.unit
        spacing: Style.unit * 2

        PushButton {
            visible: ask.otherText !== ""
            text: ask.otherText
            onClicked: {
                ask.close()
                ask.otherChosen()
            }
        }
        Item {
            Layout.fillWidth: true
        }
        PushButton {
            id: reject

            text: ask.rejectText
            onClicked: ask.close()
        }
        PushButton {
            text: ask.acceptText
            primary: !ask.destructive
            danger: ask.destructive
            onClicked: {
                ask.close()
                ask.accepted()
            }
        }
    }
}
