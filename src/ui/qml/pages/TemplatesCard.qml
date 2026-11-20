// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick

SettingsCard {
    id: card

    function insert(placeholder: string) {
        const field = card.Window.activeFocusItem as TextInput
        if (field !== null && !field.readOnly) {
            field.insert(field.cursorPosition, placeholder)
            return
        }
        card.backend.desktop.copy(placeholder)
        card.backend.say(qsTr("Copied %1. Paste it into a line.").arg(placeholder))
    }

    headerItems: Repeater {
        model: card.backend.presence.placeholders

        PushButton {
            required property string modelData

            implicitHeight: 24
            text: modelData
            font.family: "monospace"
            font.pixelSize: Style.textSmall
            focusPolicy: Qt.NoFocus
            tip: qsTr("Insert %1 where the cursor is").arg(modelData)
            onClicked: card.insert(modelData)
        }
    }
}
