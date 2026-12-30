// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtTest
import Nightcap

TestCase {
    id: testCase

    name: "Controls"
    when: windowShown
    width: 640
    height: 320
    visible: true

    Component {
        id: rowComponent

        SettingRow {
            id: row

            required property SettingItem setting
            readonly property SettingControl control: control

            width: 600
            label: row.setting.label
            hint: "A hint"
            item: row.setting

            SettingControl {
                id: control

                setting: row.setting
            }
        }
    }
    Component {
        id: refusingSlider

        // Its owner never takes the new value, as when a save is refused.
        SliderControl {
            width: 300
            name: "Refused"
            maximum: 50
            unit: "%"
            zeroLabel: "Off"
        }
    }
    SignalSpy {
        id: actions

        target: harness.backend.config
        signalName: "actionRequested"
    }

    function make(setting) {
        verify(setting !== null, "the schema has a setting of this kind")
        const row = createTemporaryObject(rowComponent, testCase, {"setting": setting})
        verify(row !== null)
        verify(row.control.item !== null)
        waitForRendering(row)
        return row
    }
    function type(text) {
        keySequence(StandardKey.SelectAll)
        for (const letter of text)
            keyClick(letter)
    }
    function pressReset(row) {
        const reset = findChild(row, "reset")
        verify(reset.visible)
        mouseClick(reset)
    }

    function cleanup() {
        compare(harness.warnings.length, 0, harness.warnings.join("\n"))
    }

    function test_every_kind_has_an_accessible_name_data() {
        return [
            {"tag": "toggle", "kind": SettingItem.Toggle},
            {"tag": "segmented", "kind": SettingItem.Segmented},
            {"tag": "frame rate", "kind": SettingItem.FrameRate},
            {"tag": "number", "kind": SettingItem.Number},
            {"tag": "slider", "kind": SettingItem.Slider},
            {"tag": "preset slider", "kind": SettingItem.PresetSlider},
            {"tag": "text", "kind": SettingItem.Text},
            {"tag": "secret", "kind": SettingItem.Secret},
            {"tag": "file", "kind": SettingItem.File},
            {"tag": "device", "kind": SettingItem.Device},
            {"tag": "host and port", "kind": SettingItem.HostPort},
            {"tag": "action", "kind": SettingItem.Action},
            {"tag": "key", "kind": SettingItem.KeyBind}
        ]
    }
    function test_every_kind_has_an_accessible_name(data) {
        verify(harness.item("network.proxy_username").set("someone"))
        verify(harness.item("graphics.upscaler").choose("sgsr2"))
        const setting = harness.first(data.kind)
        // Custom shows the slider, so both parts are named.
        if (data.kind === SettingItem.PresetSlider)
            verify(setting.choose("custom"))
        const row = make(setting)
        compare(harness.unnamed(row).join(", "), "")
        verify(harness.nameOf(row.control.item) !== "" || row.control.item.children.length > 0)
    }

    function test_toggle_edits_from_mouse_and_keyboard_and_resets() {
        const setting = harness.first(SettingItem.Toggle)
        const row = make(setting)
        setting.reset()
        const initial = setting.value
        const control = row.control.item
        compare(harness.nameOf(control), setting.label)
        compare(control.checked, initial === true)
        mouseClick(control)
        compare(setting.value, !initial)
        compare(control.checked, !initial, "the switch follows the saved value")
        verify(setting.changed)
        control.forceActiveFocus()
        keyClick(Qt.Key_Space)
        compare(setting.value, initial)
        mouseClick(findChild(row, "rowLabel"))
        compare(setting.value, !initial, "the label flips it too")
        pressReset(row)
        compare(setting.value, initial)
        verify(!setting.changed)
    }

    function test_on_off_choice_saves_its_own_words() {
        const setting = harness.item("graphics.vsync")
        const row = make(setting)
        setting.reset()
        compare(setting.choice, "off")
        mouseClick(row.control.item)
        compare(setting.choice, "on")
        mouseClick(findChild(row, "rowLabel"))
        compare(setting.choice, "off")
    }

    function test_slider_saves_once_per_drag_and_steps_by_key() {
        const setting = harness.item("input.controller_deadzone")
        const row = make(setting)
        row.control.unit = "%"
        row.control.zeroLabel = "Off"
        setting.reset()
        const readout = row.control.item.children[0]
        const track = row.control.item.children[1]
        compare(readout.text, "Off")
        track.forceActiveFocus()
        keyClick(Qt.Key_Right)
        compare(setting.number, 1)
        compare(readout.text, "1%")
        let saves = 0
        const counter = () => saves++
        setting.valueChanged.connect(counter)
        mouseDrag(track, track.width * 0.1, track.height / 2, track.width * 0.5, 0)
        setting.valueChanged.disconnect(counter)
        compare(saves, 1)
        verify(setting.number > 20 && setting.number < 40, String(setting.number))
        pressReset(row)
        compare(setting.number, 0)
        compare(readout.text, "Off")
    }

    function test_slider_shows_the_saved_value_when_a_save_is_refused() {
        const slider = createTemporaryObject(refusingSlider, testCase)
        verify(slider !== null)
        waitForRendering(slider)
        const readout = slider.children[0]
        const track = slider.children[1]
        track.forceActiveFocus()
        keyClick(Qt.Key_Right)
        compare(track.value, 0)
        compare(readout.text, "Off")
        mouseDrag(track, track.width * 0.1, track.height / 2, track.width * 0.5, 0)
        compare(track.value, 0)
        compare(readout.text, "Off")
    }

    function test_text_commits_on_enter_reverts_on_escape_and_resets() {
        const setting = harness.item("window.title")
        const row = make(setting)
        const field = row.control.item
        const initial = setting.value
        field.forceActiveFocus()
        type("Draft")
        compare(field.text, "Draft")
        keyClick(Qt.Key_Escape)
        compare(field.text, initial)
        compare(setting.value, initial)
        type("My game")
        keyClick(Qt.Key_Return)
        compare(setting.value, "My game")
        pressReset(row)
        verify(!setting.changed)
        compare(field.text, setting.value)
    }

    function test_number_commits_clamps_reverts_and_resets() {
        // Its default is below its maximum, so a clamped value can be reset.
        const setting = harness.item("window.width")
        const row = make(setting)
        setting.reset()
        const initial = setting.number
        const wanted = initial === setting.minimum ? setting.minimum + setting.step : setting.minimum
        mouseClick(row.control.item)
        type(String(wanted))
        keyClick(Qt.Key_Return)
        compare(setting.number, wanted)
        type("7")
        keyClick(Qt.Key_Escape)
        compare(setting.number, wanted)
        type(String(setting.maximum) + "0")
        keyClick(Qt.Key_Return)
        compare(setting.number, setting.maximum)
        pressReset(row)
        compare(setting.number, initial)
    }

    function test_a_choice_picks_from_its_dropdown_and_resets() {
        const setting = harness.item("graphics.present_mode")
        const row = make(setting)
        setting.reset()
        const initial = setting.choice
        const other = setting.choices[0].value === initial ? 1 : 0
        const combo = row.control.item
        mouseClick(combo)
        tryVerify(() => combo.popup.opened)
        combo.popup.contentItem.currentIndex = other
        mouseClick(combo.popup.contentItem.itemAtIndex(other))
        compare(setting.choice, setting.choices[other].value)
        pressReset(row)
        compare(setting.choice, initial)
    }

    function test_a_key_is_set_by_pressing_it() {
        const setting = harness.item("overlay.edit_key")
        const row = make(setting)
        setting.reset()
        const recorder = row.control.item
        const button = findChild(recorder, "record")
        compare(button.text, "F8")

        // Key, its Linux number and what it is saved as. Enter and Space would press the button themselves.
        for (const [key, number, name] of [[Qt.Key_F9, 67, "f9"], [Qt.Key_Control, 29, "left_ctrl"],
                                           [Qt.Key_Space, 57, "space"], [Qt.Key_Return, 28, "enter"],
                                           [Qt.Key_Tab, 15, "tab"]]) {
            mouseClick(button)
            verify(recorder.recording, name)
            harness.press(button, key, number + 8)
            compare(setting.choice, name)
            verify(!recorder.recording, name)
            tryVerify(() => button.activeFocus)
        }
        for (const [side, name] of [[Qt.BackButton, "mouse_4"], [Qt.ForwardButton, "mouse_5"],
                                    [Qt.MiddleButton, "mouse_middle"], [Qt.LeftButton, "mouse_middle"]]) {
            mouseClick(button)
            mouseClick(button, button.width / 2, button.height / 2, side)
            compare(setting.choice, name)
            verify(!recorder.recording, name)
        }

        mouseClick(button)
        harness.press(button, Qt.Key_VolumeUp, 115 + 8)
        verify(recorder.recording && recorder.refused)
        harness.press(button, Qt.Key_Escape, 1 + 8)
        verify(!recorder.recording)
        compare(setting.choice, "mouse_middle")

        const unset = findChild(recorder, "unset")
        mouseClick(unset)
        compare(setting.choice, "off")
        verify(!unset.visible)
        pressReset(row)
        compare(setting.choice, "f8")
    }

    function test_an_inactive_setting_is_disabled_and_says_why() {
        const setting = harness.inactive()
        const row = make(setting)
        verify(setting.inactiveReason !== "")
        compare(row.message, setting.inactiveReason)
        row.quietReason = true
        compare(row.message, "A hint")
        verify(!row.control.enabled)
        const before = setting.value
        mouseClick(row.control.item)
        compare(setting.value, before)
    }

    Component {
        id: buttonComponent

        PushButton {
            text: "Apply"
        }
    }

    // A button's face answers the pointer: one step up on hover, another on press, back at rest.
    function test_a_button_face_steps_with_hover_and_press() {
        const button = createTemporaryObject(buttonComponent, testCase, {"x": 20, "y": 20})
        const face = findChild(button, "buttonFace")
        verify(face !== null)
        mouseMove(testCase, 0, 0)
        tryCompare(button, "stage", 0)
        const rest = face.color.toString()
        mouseMove(button, button.width / 2, button.height / 2)
        tryCompare(button, "stage", 1)
        tryVerify(() => face.color.toString() !== rest)
        mousePress(button, button.width / 2, button.height / 2)
        tryCompare(button, "stage", 2)
        mouseRelease(button, button.width / 2, button.height / 2)
        mouseMove(testCase, 0, 0)
        tryCompare(button, "stage", 0)
        tryVerify(() => face.color.toString() === rest, 3000, face.color + " " + rest)
    }

    Component {
        id: dockButtonComponent

        DockButton {
            text: "Play"
        }
    }

    function test_a_dock_button_shows_the_hand_only_when_it_can_be_used() {
        const button = createTemporaryObject(dockButtonComponent, testCase)
        const pointer = findChild(button, "pointer")
        verify(pointer !== null)
        compare(pointer.cursorShape, Qt.PointingHandCursor)
        button.blocked = "Not now"
        compare(pointer.cursorShape, Qt.ArrowCursor)
    }

    function test_an_action_reports_its_key() {
        const setting = harness.first(SettingItem.Action)
        const row = make(setting)
        actions.clear()
        mouseClick(row.control.item)
        compare(actions.count, 1)
        compare(actions.signalArguments[0][0], setting.key)
    }
}
