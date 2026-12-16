// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

SettingsCard {
    id: card

    readonly property ReplacementsController replacements: card.backend.replacements
    property string picking: ""

    readonly property bool anyCustom: card.replacements.sounds.some(sound => sound.custom)

    Component.onCompleted: card.replacements.load()

    headerItems: [
        PushButton {
            text: qsTr("Open folder")
            tip: qsTr("Show your cursors and sounds, one folder each")
            onClicked: card.backend.desktop.openFolder(card.replacements.folder)
        },
        PushButton {
            text: qsTr("Reset all")
            tip: qsTr("Use Roblox's sounds for every character sound")
            enabled: card.anyCustom && !card.replacements.busy
            onClicked: card.replacements.resetAll("sound")
        }
    ]

    lead: [
        MessageLine {
            visible: card.replacements.error !== "" && card.replacements.errorKind === "sound"
            text: card.replacements.error
            tone: "bad"
            dismissible: true
            onDismissed: card.replacements.dismiss()
        },
        Repeater {
            model: card.replacements.sounds

            SettingRow {
                id: soundRow

                required property var modelData

                label: soundRow.modelData.label
                hint: soundRow.modelData.name
                rowKey: "sound." + soundRow.modelData.id

                // As on every row: the reset beside its control, shown once a sound of yours replaces Roblox's.
                PushButton {
                    readonly property bool shown: soundRow.modelData.custom

                    quiet: true
                    glyph: "reset"
                    tip: qsTr("Use Roblox's %1 sound").arg(soundRow.modelData.label)
                    enabled: shown && !card.replacements.busy
                    opacity: shown ? Style.muted : 0
                    Accessible.ignored: !shown
                    onClicked: card.replacements.reset(soundRow.modelData.id)
                }
                PushButton {
                    text: qsTr("Choose…")
                    tip: qsTr("Pick an OGG, MP3 or WAV file for %1").arg(soundRow.modelData.label)
                    enabled: !card.replacements.busy
                    onClicked: {
                        card.picking = soundRow.modelData.id
                        picker.active = true
                    }
                }
            }
        }
    ]

    Loader {
        id: picker

        active: false
        sourceComponent: SystemFileDialog {
            title: qsTr("Choose a Sound")
            nameFilters: [qsTr("Sounds (*.ogg *.mp3 *.wav)"), qsTr("All files (*)")]
            Component.onCompleted: open()
            onAccepted: {
                card.replacements.choose(card.picking, selectedFile)
                picker.active = false
            }
            onRejected: picker.active = false
        }
    }
}
