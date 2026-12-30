// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

RowLayout {
    id: recorder

    required property SettingItem item
    property string label: ""
    property bool recording: false
    property bool refused: false

    objectName: "keyRecorder"

    function open() {
        recorder.refused = false
        recorder.recording = true
        listener.forceActiveFocus()
    }
    function close() {
        recorder.recording = false
    }

    spacing: Style.unit * 1.5

    PushButton {
        id: button

        objectName: "record"
        Layout.fillWidth: true
        primary: recorder.recording
        text: !recorder.recording ? recorder.item.keyLabel
            : recorder.refused ? qsTr("Try another one") : qsTr("Press a key…")
        tip: recorder.item.help
        Accessible.name: qsTr("%1: %2").arg(recorder.label).arg(button.text)
        onClicked: recorder.open()
    }
    PushButton {
        objectName: "unset"
        visible: recorder.item.choice !== "off"
        quiet: true
        glyph: "close"
        tip: qsTr("Turn off %1").arg(recorder.label.toLowerCase())
        onClicked: recorder.item.set("off")
    }

    // Apart from the button, which would act on Enter and Space before they could be recorded.
    Item {
        id: listener

        objectName: "listener"
        visible: recorder.recording || listener.activeFocus
        Layout.preferredWidth: 0
        Layout.leftMargin: -recorder.spacing
        onActiveFocusChanged: if (!listener.activeFocus) recorder.close()
        Keys.onShortcutOverride: event => event.accepted = recorder.recording
        Keys.onPressed: event => {
            event.accepted = true
            // A repeat is the Enter that started it, still held.
            if (!recorder.recording || event.isAutoRepeat)
                return
            if (event.key === Qt.Key_Escape || recorder.item.recordKey(event.nativeScanCode))
                recorder.close()
            else
                recorder.refused = true
        }
        // Focus goes back once the key is up, or letting go of Space would press the button.
        Keys.onReleased: event => {
            event.accepted = true
            if (!recorder.recording && !event.isAutoRepeat)
                button.forceActiveFocus()
        }

        // Over the whole window: the pointer may have left the button, and a click elsewhere cancels.
        MouseArea {
            parent: recorder.Window.contentItem
            anchors.fill: parent
            z: 1000
            visible: recorder.recording
            acceptedButtons: Qt.AllButtons
            onPressed: mouse => {
                recorder.item.recordButton(mouse.button)
                recorder.close()
                button.forceActiveFocus()
            }
        }
    }
}
