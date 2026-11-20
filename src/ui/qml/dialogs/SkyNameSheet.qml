// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

Sheet {
    id: sheet

    property SkyController sky: null
    property string current: ""

    function ask(name: string) {
        sheet.current = name
        field.value = name
        field.text = name
        sheet.open()
    }
    function accept() {
        if (field.text.trim() === "")
            return
        sheet.sky.rename(sheet.current, field.text)
        sheet.close()
    }

    heading: qsTr("Rename “%1”").arg(sheet.current)
    onOpened: {
        field.forceActiveFocus()
        field.selectAll()
    }

    Field {
        id: field

        Layout.fillWidth: true
        name: qsTr("Sky name")
        onAccepted: sheet.accept()
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: Style.unit * 2

        Item {
            Layout.fillWidth: true
        }
        PushButton {
            text: qsTr("Cancel")
            onClicked: sheet.close()
        }
        PushButton {
            text: qsTr("Rename")
            primary: true
            enabled: field.text.trim() !== ""
            onClicked: sheet.accept()
        }
    }
}
