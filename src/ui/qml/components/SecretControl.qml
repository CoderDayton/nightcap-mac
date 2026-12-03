// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

RowLayout {
    id: secret

    required property SettingItem item
    property string label: ""
    property string placeholder: ""
    property bool shown: false

    spacing: Style.unit * 1.5

    Field {
        id: field

        Layout.fillWidth: true
        name: secret.label
        detail: secret.item.help
        value: secret.item.value ?? ""
        placeholderText: secret.placeholder
        echoMode: secret.shown ? TextInput.Normal : TextInput.Password
        trailing: eye.width
        invalid: secret.item.error !== ""
        onCommitted: text => {
            if (secret.item.set(text))
                field.revert()
        }

        Connections {
            target: secret.item
            function onFlushRequested() {
                field.flush()
            }
        }
        // Inside the box, so the box ends where every other control does.
        PushButton {
            id: eye

            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            height: parent.height
            quiet: true
            glyph: "eye"
            checkable: true
            checked: secret.shown
            tip: secret.shown ? qsTr("Hide %1").arg(secret.label) : qsTr("Show %1").arg(secret.label)
            onClicked: secret.shown = !secret.shown
        }
    }
}
