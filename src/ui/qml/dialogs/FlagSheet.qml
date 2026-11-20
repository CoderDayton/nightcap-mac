// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

Sheet {
    id: sheet

    property FFlagsController fflags: null
    property string problem: ""

    function accept() {
        if (sheet.fflags.setValue(flagName.text, flagValue.text)) {
            sheet.close()
            return
        }
        sheet.problem = sheet.fflags.error
        sheet.fflags.dismiss()
    }

    heading: qsTr("Add a Flag")
    onAboutToShow: {
        sheet.problem = ""
        flagName.text = ""
        flagValue.text = "true"
    }
    onOpened: flagName.forceActiveFocus()

    Field {
        id: flagName

        Layout.fillWidth: true
        mono: true
        name: qsTr("Flag name")
        placeholderText: qsTr("FFlagExample")
        onAccepted: flagValue.forceActiveFocus()
        onTextEdited: sheet.problem = ""
    }
    Field {
        id: flagValue

        Layout.fillWidth: true
        mono: true
        name: qsTr("Value")
        value: "true"
        detail: qsTr("true, false, a whole number or text in quotes")
        placeholderText: qsTr("true, 240 or \"text\"")
        invalid: sheet.problem !== ""
        onAccepted: sheet.accept()
        onTextEdited: sheet.problem = ""
    }
    NoteLabel {
        text: sheet.problem !== "" ? sheet.problem : qsTr("Roblox reads true, false, a whole number or text in quotes.")
        Accessible.role: sheet.problem !== "" ? Accessible.AlertMessage : Accessible.StaticText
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
            text: qsTr("Add flag")
            primary: true
            enabled: flagName.text.trim() !== ""
            onClicked: sheet.accept()
        }
    }
}
