// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

Loader {
    id: control

    required property SettingItem setting
    property string label: control.setting.label
    property string placeholder: ""
    property string unit: ""
    property string zeroLabel: ""
    // A slider's lowest point, when the card raises it above the setting's own.
    property real minimum: control.setting.minimum
    readonly property list<Component> kinds: [
        toggle, combo, combo, frameRate, number, text, secret, file, combo, text, action, choiceOrFile, slider,
        presetSlider, picture, keyBind
    ]
    readonly property bool typed: control.setting.kind === SettingItem.Text || control.setting.kind === SettingItem.Secret
        || control.setting.kind === SettingItem.File || control.setting.kind === SettingItem.HostPort
        || (control.setting.kind === SettingItem.ChoiceOrFile && control.setting.choice === "custom")

    readonly property bool isSwitch: control.setting.switchable || control.setting.kind === SettingItem.Toggle
    // Buttons and switches keep their size; the rest fill the row's control column.
    readonly property bool stretches: control.setting.kind !== SettingItem.Action && !control.isSwitch
    // False in a row that spans the card, such as a long text field.
    property bool inColumn: true

    Layout.fillWidth: control.typed || control.stretches
    // Small, so the column width decides and a wide field cannot push it out.
    Layout.preferredWidth: control.stretches && control.inColumn ? Style.px(60) : -1
    sourceComponent: control.setting.switchable ? toggle : control.kinds[control.setting.kind]

    Component {
        id: toggle

        Toggle {
            readonly property bool named: control.setting.kind !== SettingItem.Toggle

            name: control.label
            detail: control.setting.help
            on: named ? control.setting.choice === "on" : control.setting.value === true
            onFlipped: on => named ? control.setting.choose(on ? "on" : "off") : control.setting.set(on)
        }
    }
    Component {
        id: combo

        Combo {
            name: control.label
            detail: control.setting.help
            options: control.setting.choices
            current: control.setting.choice
            onPicked: value => control.setting.choose(value)
        }
    }
    Component {
        id: frameRate

        RowLayout {
            spacing: Style.unit * 2

            Combo {
                Layout.fillWidth: true
                name: control.label
                detail: control.setting.help
                options: control.setting.choices
                current: control.setting.choice
                onPicked: value => {
                    // Read first: choosing rebuilds the list.
                    const notice = options.find(option => option.value === value)?.notice ?? ""
                    if (control.setting.choose(value) && notice !== "") {
                        noticeSheet.text = notice
                        noticeSheet.open()
                    }
                }
            }
            Sheet {
                id: noticeSheet

                property string text: ""

                objectName: "choiceNotice"
                heading: qsTr("Check your display settings")

                Words {
                    Layout.fillWidth: true
                    text: noticeSheet.text
                    wrapMode: Text.Wrap
                }
                PushButton {
                    Layout.alignment: Qt.AlignRight
                    text: qsTr("OK")
                    primary: true
                    onClicked: noticeSheet.close()
                }
            }
            NumberField {
                id: rateField

                visible: control.setting.choice === "custom"
                name: qsTr("Custom frame rate")
                value: control.setting.number
                minimum: control.setting.minimum
                maximum: control.setting.maximum
                step: control.setting.step
                unit: control.unit
                fieldWidth: Style.px(64)
                onCommitted: value => control.setting.setNumber(value)

                Connections {
                    target: control.setting
                    function onFlushRequested() {
                        rateField.flush()
                    }
                }
            }
        }
    }
    Component {
        id: choiceOrFile

        RowLayout {
            spacing: Style.unit * 2

            Combo {
                Layout.fillWidth: control.setting.choice !== "custom"
                name: control.label
                detail: control.setting.help
                options: control.setting.choices
                current: control.setting.choice
                onPicked: value => control.setting.choose(value)
            }
            FileControl {
                visible: control.setting.choice === "custom"
                Layout.fillWidth: true
                item: control.setting
                label: qsTr("Runtime manifest")
                placeholder: qsTr("Path to a runtime's JSON manifest")
                // A listed name is not a path, so the field starts empty.
                path: control.setting.choices.some(entry => entry.value === control.setting.value)
                    ? "" : (control.setting.value ?? "")
            }
        }
    }
    Component {
        id: number

        NumberField {
            id: numberField

            name: control.label
            detail: control.setting.help
            value: control.setting.number
            minimum: control.setting.minimum
            maximum: control.setting.maximum
            step: control.setting.step
            unit: control.unit
            zeroLabel: control.zeroLabel
            stretch: true
            onCommitted: value => control.setting.setNumber(value)

            Connections {
                target: control.setting
                function onFlushRequested() {
                    numberField.flush()
                }
            }
        }
    }
    Component {
        id: slider

        SliderControl {
            name: control.label
            detail: control.setting.help
            value: control.setting.number
            minimum: control.minimum
            maximum: control.setting.maximum
            step: control.setting.step
            unit: control.unit
            zeroLabel: control.zeroLabel
            onCommitted: value => control.setting.setNumber(value)
        }
    }
    Component {
        id: presetSlider

        ColumnLayout {
            spacing: Style.unit

            Combo {
                Layout.fillWidth: true
                name: control.label
                detail: control.setting.help
                options: control.setting.choices
                current: control.setting.choice
                onPicked: value => control.setting.choose(value)
            }
            SliderControl {
                Layout.fillWidth: true
                visible: control.setting.choice === "custom"
                name: qsTr("Custom %1").arg(control.label.toLowerCase())
                detail: control.setting.help
                value: control.setting.number
                minimum: control.setting.minimum
                maximum: control.setting.maximum
                step: control.setting.step
                unit: control.unit
                zeroLabel: control.zeroLabel
                onCommitted: value => control.setting.setNumber(value)
            }
        }
    }
    Component {
        id: text

        Field {
            id: textField

            name: control.label
            detail: control.setting.help
            value: control.setting.value ?? ""
            placeholderText: control.placeholder
            mono: control.setting.kind === SettingItem.HostPort
            invalid: control.setting.error !== ""
            onCommitted: text => {
                if (control.setting.set(text))
                    textField.revert()
            }

            Connections {
                target: control.setting
                function onFlushRequested() {
                    textField.flush()
                }
            }
        }
    }
    Component {
        id: secret

        SecretControl {
            item: control.setting
            label: control.label
            placeholder: control.placeholder
        }
    }
    Component {
        id: file

        FileControl {
            item: control.setting
            label: control.label
            placeholder: control.placeholder
        }
    }
    Component {
        id: picture

        PictureControl {
            item: control.setting
            label: control.label
        }
    }
    Component {
        id: keyBind

        KeyRecorder {
            item: control.setting
            label: control.label
        }
    }
    Component {
        id: action

        PushButton {
            text: control.setting.label
            tip: control.setting.help
            onClicked: control.setting.trigger()
        }
    }
}
