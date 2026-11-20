// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

Sheet {
    id: sheet

    property FFlagsController fflags: null
    property string mode: "new"
    property string problem: ""
    readonly property var headings: ({
            "new": qsTr("New Preset"),
            "duplicate": qsTr("Duplicate “%1”").arg(sheet.fflags.preset),
            "rename": qsTr("Rename “%1”").arg(sheet.fflags.preset)
        })
    readonly property var accepts: ({
            "new": qsTr("Create"),
            "duplicate": qsTr("Duplicate"),
            "rename": qsTr("Rename")
        })

    function ask(mode: string) {
        sheet.mode = mode
        sheet.problem = ""
        field.value = mode === "rename" ? sheet.fflags.preset
            : sheet.fflags.suggestName(mode === "new" ? qsTr("New preset") : qsTr("%1 copy").arg(sheet.fflags.preset))
        field.text = field.value
        sheet.open()
    }
    function accept() {
        sheet.problem = sheet.fflags.nameProblem(field.text, sheet.mode === "rename")
        if (sheet.problem !== "")
            return
        const done = sheet.mode === "new" ? sheet.fflags.create(field.text)
            : sheet.mode === "duplicate" ? sheet.fflags.duplicate(field.text) : sheet.fflags.rename(field.text)
        if (done)
            sheet.close()
        else
            sheet.problem = sheet.fflags.error
    }

    heading: sheet.headings[sheet.mode]
    onOpened: {
        field.forceActiveFocus()
        field.selectAll()
    }

    Field {
        id: field

        Layout.fillWidth: true
        name: qsTr("Preset name")
        invalid: sheet.problem !== ""
        onAccepted: sheet.accept()
        onTextEdited: sheet.problem = ""
    }
    NoteLabel {
        visible: sheet.problem !== ""
        text: sheet.problem
        Accessible.role: Accessible.AlertMessage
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
            text: sheet.accepts[sheet.mode]
            primary: true
            onClicked: sheet.accept()
        }
    }
}
