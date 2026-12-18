// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Sheet {
    id: sheet

    property LaunchOptionsController launch: null
    property int index: -1
    property bool switchedOn: true
    property string editing: ""
    readonly property string problem: variableName.text === "" ? "" : sheet.launch.checkName(variableName.text)
    readonly property bool managed: sheet.problem === "" && sheet.launch.managed(variableName.text)
    signal saved(int index, string name, string value, bool enabled)

    function edit(index: int, name: string, value: string, enabled: bool) {
        sheet.index = index
        sheet.switchedOn = enabled
        sheet.editing = name
        variableName.text = name
        variableValue.text = value
        sheet.open()
    }
    function accept() {
        if (sheet.launch.checkName(variableName.text) !== "")
            return
        sheet.saved(sheet.index, variableName.text.trim(), variableValue.text, sheet.switchedOn)
        sheet.close()
    }

    heading: sheet.index < 0 ? qsTr("Add a Variable") : qsTr("Edit %1").arg(sheet.editing)
    onOpened: (sheet.index < 0 ? variableName : variableValue).forceActiveFocus()

    Field {
        id: variableName

        Layout.fillWidth: true
        mono: true
        name: qsTr("Name")
        placeholderText: "MESA_SHADER_CACHE_MAX_SIZE"
        invalid: sheet.problem !== ""
        // A pasted NAME=value fills both fields.
        onTextEdited: {
            const equals = variableName.text.indexOf("=")
            if (equals > 0) {
                variableValue.text = variableName.text.slice(equals + 1)
                variableName.text = variableName.text.slice(0, equals)
                variableValue.forceActiveFocus()
            }
        }
        onAccepted: variableValue.forceActiveFocus()
    }
    Field {
        id: variableValue

        Layout.fillWidth: true
        mono: true
        name: qsTr("Value")
        placeholderText: "4G"
        onAccepted: sheet.accept()
    }
    NoteLabel {
        text: sheet.problem !== "" ? sheet.problem
            : sheet.managed ? qsTr("Nightcap or your desktop already sets %1 for the game; this replaces it.")
                .arg(variableName.text.trim())
            : qsTr("Passed as written, without quotes or $ expansion. Applies the next time the game starts.")
        color: sheet.problem !== "" ? Kirigami.Theme.negativeTextColor
            : sheet.managed ? Kirigami.Theme.neutralTextColor : Kirigami.Theme.textColor
        opacity: sheet.problem !== "" || sheet.managed ? 1 : Style.muted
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
            text: sheet.index < 0 ? qsTr("Add variable") : qsTr("Save")
            primary: true
            enabled: variableName.text.trim() !== "" && sheet.problem === ""
            onClicked: sheet.accept()
        }
    }
}
