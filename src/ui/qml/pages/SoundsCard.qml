// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Dialogs
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

SettingsCard {
    id: card

    readonly property ReplacementsController replacements: card.backend.replacements
    property string picking: ""

    Component.onCompleted: card.replacements.load()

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
                rowKey: "sound." + soundRow.modelData.id
                fill: true

                RowLayout {
                    Layout.fillWidth: true
                    spacing: Style.unit * 2

                    Words {
                        Layout.fillWidth: true
                        text: soundRow.modelData.name
                        color: soundRow.modelData.custom ? Kirigami.Theme.textColor
                            : Qt.alpha(Kirigami.Theme.textColor, Style.muted)
                        elide: Text.ElideMiddle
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
                    PushButton {
                        quiet: true
                        glyph: "reset"
                        tip: qsTr("Use Roblox's %1 sound").arg(soundRow.modelData.label)
                        enabled: soundRow.modelData.custom && !card.replacements.busy
                        onClicked: card.replacements.reset(soundRow.modelData.id)
                    }
                }
            }
        }
    ]

    Loader {
        id: picker

        active: false
        sourceComponent: FileDialog {
            title: qsTr("Choose a Sound")
            nameFilters: [qsTr("Sounds (*.ogg *.mp3 *.wav)"), qsTr("All files (*)")]
            visible: true
            onAccepted: {
                card.replacements.choose(card.picking, selectedFile)
                picker.active = false
            }
            onRejected: picker.active = false
        }
    }
}
