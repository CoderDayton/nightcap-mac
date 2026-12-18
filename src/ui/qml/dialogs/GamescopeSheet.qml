// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

Sheet {
    id: sheet

    property LaunchOptionsController launch: null
    property string wrapper: ""
    property size screen: Qt.size(0, 0)
    property bool present: false
    property string scaler: ""
    property bool fullscreen: true
    readonly property bool gameSized: (gameWidth.text === "") === (gameHeight.text === "")
    readonly property bool outputSized: (outputWidth.text === "") === (outputHeight.text === "")
    readonly property var presets: [[1024, 768], [1280, 960], [1440, 1080]]
    readonly property var scalers: [["", qsTr("Auto")], ["stretch", qsTr("Stretch")], ["fit", qsTr("Fit")],
        ["fill", qsTr("Fill")]]
    signal applied(string wrapper)

    function shown(value: int): string {
        return value > 0 ? String(value) : ""
    }
    function apply() {
        sheet.applied(sheet.launch.withGamescope(sheet.wrapper, {
            "width": Number(gameWidth.text),
            "height": Number(gameHeight.text),
            "outputWidth": Number(outputWidth.text),
            "outputHeight": Number(outputHeight.text),
            "scaler": sheet.scaler,
            "fullscreen": sheet.fullscreen
        }))
        sheet.close()
    }

    heading: qsTr("gamescope")
    preferredWidth: Style.px(460)
    onAboutToShow: {
        const options = sheet.launch.gamescope(sheet.wrapper)
        sheet.present = options.present
        sheet.scaler = options.scaler
        sheet.fullscreen = options.fullscreen
        gameWidth.text = sheet.shown(options.width)
        gameHeight.text = sheet.shown(options.height)
        outputWidth.text = options.present ? sheet.shown(options.outputWidth) : sheet.shown(sheet.screen.width)
        outputHeight.text = options.present ? sheet.shown(options.outputHeight) : sheet.shown(sheet.screen.height)
    }

    NoteLabel {
        text: qsTr("Draws the game at one size and scales it to another. A 4:3 game size with Stretch gives stretched "
                   + "resolution.")
        maximumLineCount: 3
    }
    GridLayout {
        Layout.fillWidth: true
        columns: 2
        columnSpacing: Style.unit * 4
        rowSpacing: Style.unit * 3

        Words {
            text: qsTr("Game")
            Layout.alignment: Qt.AlignTop
            Layout.topMargin: Style.unit * 1.5
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: Style.unit * 2

            RowLayout {
                spacing: Style.unit * 2

                Field {
                    id: gameWidth

                    Layout.preferredWidth: Style.px(76)
                    mono: true
                    name: qsTr("Game width")
                    placeholderText: qsTr("width")
                    validator: IntValidator { bottom: 1; top: 16384 }
                    invalid: !sheet.gameSized
                }
                Words {
                    text: "×"
                    opacity: Style.muted
                }
                Field {
                    id: gameHeight

                    Layout.preferredWidth: Style.px(76)
                    mono: true
                    name: qsTr("Game height")
                    placeholderText: qsTr("height")
                    validator: IntValidator { bottom: 1; top: 16384 }
                    invalid: !sheet.gameSized
                }
            }
            Flow {
                Layout.fillWidth: true
                spacing: Style.unit * 1.5

                Repeater {
                    model: sheet.presets

                    Segment {
                        id: preset

                        required property var modelData

                        text: preset.modelData[0] + "×" + preset.modelData[1]
                        font.family: "monospace"
                        font.pixelSize: Style.textSmall
                        implicitHeight: Style.px(24)
                        on: gameWidth.text === String(preset.modelData[0])
                            && gameHeight.text === String(preset.modelData[1])
                        groupName: qsTr("4:3 game sizes")
                        onClicked: {
                            gameWidth.text = String(preset.modelData[0])
                            gameHeight.text = String(preset.modelData[1])
                        }
                    }
                }
            }
        }

        Words {
            text: qsTr("Output")
            Layout.alignment: Qt.AlignTop
            Layout.topMargin: Style.unit * 1.5
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: Style.unit * 2

            RowLayout {
                spacing: Style.unit * 2

                Field {
                    id: outputWidth

                    Layout.preferredWidth: Style.px(76)
                    mono: true
                    name: qsTr("Output width")
                    placeholderText: qsTr("width")
                    validator: IntValidator { bottom: 1; top: 16384 }
                    invalid: !sheet.outputSized
                }
                Words {
                    text: "×"
                    opacity: Style.muted
                }
                Field {
                    id: outputHeight

                    Layout.preferredWidth: Style.px(76)
                    mono: true
                    name: qsTr("Output height")
                    placeholderText: qsTr("height")
                    validator: IntValidator { bottom: 1; top: 16384 }
                    invalid: !sheet.outputSized
                }
                PushButton {
                    visible: sheet.screen.width > 0
                    quiet: true
                    text: qsTr("This screen")
                    tip: qsTr("%1×%2").arg(sheet.screen.width).arg(sheet.screen.height)
                    onClicked: {
                        outputWidth.text = String(sheet.screen.width)
                        outputHeight.text = String(sheet.screen.height)
                    }
                }
            }
        }

        Words {
            text: qsTr("Scaling")
        }
        RowLayout {
            spacing: Style.unit * 1.5

            Repeater {
                model: sheet.scalers

                Segment {
                    id: scaling

                    required property var modelData

                    text: scaling.modelData[1]
                    on: sheet.scaler === scaling.modelData[0]
                    groupName: qsTr("Scaling")
                    onClicked: sheet.scaler = scaling.modelData[0]
                }
            }
        }

        Words {
            text: qsTr("Fullscreen")
        }
        Toggle {
            name: qsTr("Fullscreen")
            on: sheet.fullscreen
            onFlipped: wanted => sheet.fullscreen = wanted
        }
    }
    NoteLabel {
        text: sheet.scaler === "stretch" ? qsTr("Stretch fills the screen whatever the game's shape.")
            : sheet.scaler === "fit" ? qsTr("Fit keeps the game's shape, with bars at the sides.")
            : sheet.scaler === "fill" ? qsTr("Fill keeps the game's shape and crops what doesn't fit.")
            : qsTr("Auto lets gamescope pick.")
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: Style.unit * 2

        PushButton {
            visible: sheet.present
            text: qsTr("Remove")
            danger: true
            quiet: true
            onClicked: {
                sheet.applied(sheet.launch.withGamescope(sheet.wrapper, {}))
                sheet.close()
            }
        }
        Item {
            Layout.fillWidth: true
        }
        PushButton {
            text: qsTr("Cancel")
            onClicked: sheet.close()
        }
        PushButton {
            text: sheet.present ? qsTr("Save") : qsTr("Add gamescope")
            primary: true
            enabled: sheet.gameSized && sheet.outputSized
            onClicked: sheet.apply()
        }
    }
}
