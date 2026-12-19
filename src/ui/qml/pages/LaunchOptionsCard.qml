// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

SettingsCard {
    id: card

    readonly property LaunchOptionsController launch: card.backend.launchOptions
    readonly property SettingItem wrapperItem: card.backend.config.item("launch.wrapper")
    readonly property SettingItem environmentItem: card.backend.config.item("launch.environment")
    readonly property string wrapper: String(card.wrapperItem?.value ?? "")
    readonly property string environment: String(card.environmentItem?.value ?? "")
    readonly property var described: card.launch.describe(card.wrapper, card.environment)
    readonly property var variables: card.launch.variables(card.environment)
    readonly property int enabledCount: card.variables.filter(variable => variable.enabled).length
    readonly property bool splits: card.described.command !== ""
    readonly property size screen: Qt.size(Math.round(Screen.width * Screen.devicePixelRatio),
                                           Math.round(Screen.height * Screen.devicePixelRatio))

    function setWrapper(text: string) {
        card.wrapperItem.set(text)
    }
    function setVariables(text: string) {
        card.environmentItem.set(text)
    }
    function gamescopeSummary(): string {
        const options = card.launch.gamescope(card.wrapper)
        if (!options.present)
            return "gamescope"
        const game = options.width > 0 && options.height > 0 ? options.width + "×" + options.height : ""
        const output = options.outputWidth > 0 && options.outputHeight > 0
            ? options.outputWidth + "×" + options.outputHeight : ""
        if (game !== "" && output !== "")
            return "gamescope  " + game + " → " + output
        return game !== "" ? "gamescope  " + game : "gamescope"
    }

    hiddenKeys: ["launch.wrapper", "launch.environment"]

    lead: [
        SettingRow {
            item: card.wrapperItem
            label: qsTr("Wrapper")
            hint: qsTr("Programs that start the game")
            fill: true
            first: true

            Field {
                id: wrapperField

                Layout.fillWidth: true
                mono: true
                name: qsTr("Launch wrapper")
                value: card.wrapper
                placeholderText: "gamemoderun gamescope -f --"
                invalid: card.described.error !== ""
                onCommitted: text => card.setWrapper(text)
                // Narrower than most commands: show where it starts unless it's being edited.
                onTextChanged: if (!activeFocus) cursorPosition = 0
                onActiveFocusChanged: if (!activeFocus) cursorPosition = 0
            }
        },
        Flow {
            id: tools

            visible: card.launch.tools.length > 0
            Layout.fillWidth: true
            Layout.leftMargin: wrapperField.parent.x
            Layout.bottomMargin: Style.unit * 2
            spacing: Style.unit * 1.5

            Repeater {
                model: card.launch.tools

                Segment {
                    id: tool

                    required property string modelData
                    readonly property bool used: card.described.present.indexOf(tool.modelData) >= 0

                    text: tool.modelData === "gamescope" ? card.gamescopeSummary() : tool.modelData
                    font.family: "monospace"
                    font.pixelSize: Style.textSmall
                    implicitHeight: Style.px(26)
                    on: tool.used
                    multi: true
                    enabled: card.splits
                    groupName: qsTr("Installed wrappers")
                    Accessible.description: tool.modelData === "gamescope"
                        ? qsTr("Opens gamescope's resolution and scaling") : qsTr("Adds or removes %1").arg(tool.modelData)
                    onClicked: {
                        if (tool.modelData === "gamescope")
                            gamescopeSheet.open()
                        else
                            card.setWrapper(card.launch.withTool(card.wrapper, tool.modelData, !tool.used))
                    }
                }
            }
        },
        // What the game starts as, once there's anything to start it with.
        Rectangle {
            id: preview

            visible: card.wrapper !== "" || card.enabledCount > 0
            Layout.fillWidth: true
            Layout.bottomMargin: Style.unit * 2
            implicitHeight: previewColumn.implicitHeight + Style.unit * 4
            radius: Style.radiusSmall
            color: Qt.alpha(Kirigami.Theme.textColor, Style.fill)
            border.width: 1
            border.color: Qt.alpha(card.described.error !== "" ? Kirigami.Theme.negativeTextColor : Kirigami.Theme.textColor,
                                   card.described.error !== "" ? 0.5 : Style.hairline)

            ColumnLayout {
                id: previewColumn

                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: Style.unit * 3
                anchors.rightMargin: Style.unit * 3
                spacing: Style.unit

                Words {
                    text: qsTr("The game starts as")
                    font.pixelSize: Style.textSmall
                    opacity: Style.muted
                }
                Words {
                    Layout.fillWidth: true
                    visible: card.splits
                    text: card.described.command
                    font.family: "monospace"
                    font.pixelSize: Style.textSmall
                    wrapMode: Text.Wrap
                    Accessible.name: qsTr("Command: %1").arg(text)
                }
                Words {
                    Layout.fillWidth: true
                    visible: card.described.error !== ""
                    text: card.described.error
                    font.pixelSize: Style.textSmall
                    color: Kirigami.Theme.negativeTextColor
                    wrapMode: Text.Wrap
                    Accessible.role: Accessible.AlertMessage
                }
            }
        },
        SettingRow {
            item: card.environmentItem
            heading: qsTr("Environment")
            label: qsTr("Variables")
            hint: card.variables.length === 0 ? qsTr("Driver and library settings, such as RADV_PERFTEST")
                : card.enabledCount === card.variables.length ? qsTr("%n set", "", card.enabledCount)
                : qsTr("%1 of %2 on").arg(card.enabledCount).arg(card.variables.length)

            PushButton {
                text: qsTr("Add variable")
                glyph: "plus"
                onClicked: variableSheet.edit(-1, "", "", true)
            }
        },
        ColumnLayout {
            Layout.fillWidth: true
            Layout.bottomMargin: card.variables.length > 0 ? Style.unit * 2 : 0
            spacing: 0

            Repeater {
                model: card.variables

                Item {
                    id: variableRow

                    required property var modelData
                    required property int index
                    readonly property string name: variableRow.modelData.name
                    readonly property bool on: variableRow.modelData.enabled

                    Layout.fillWidth: true
                    implicitHeight: Style.px(38)

                    HoverHandler {
                        id: rowHover
                    }
                    Rectangle {
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        height: 1
                        color: Qt.alpha(Kirigami.Theme.textColor, Style.hairline * 0.6)
                    }
                    RowLayout {
                        anchors.fill: parent
                        spacing: Style.unit * 3

                        Toggle {
                            name: qsTr("Pass %1 to the game").arg(variableRow.name)
                            on: variableRow.on
                            onFlipped: wanted => card.setVariables(card.launch.withVariable(
                                card.environment, variableRow.index, variableRow.name, variableRow.modelData.value,
                                wanted))
                        }
                        Words {
                            id: assignment

                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            textFormat: Text.StyledText
                            text: "<b>" + variableRow.name + "</b>"
                                + "<font color=\"" + Qt.alpha(Kirigami.Theme.textColor, 0.45) + "\">=</font>"
                                + variableRow.modelData.value.replace(/&/g, "&amp;").replace(/</g, "&lt;")
                            font.family: "monospace"
                            font.pixelSize: Style.textSmall
                            elide: Text.ElideRight
                            opacity: variableRow.on ? 1 : Style.dim
                            Accessible.name: variableRow.name + " = " + variableRow.modelData.value

                            TapHandler {
                                onTapped: variableSheet.edit(variableRow.index, variableRow.name,
                                                             variableRow.modelData.value, variableRow.on)
                            }
                            HoverHandler {
                                cursorShape: Qt.PointingHandCursor
                            }
                        }
                        Chip {
                            visible: variableRow.modelData.managed
                            text: qsTr("Replaces Nightcap's")
                            tone: "warn"
                        }
                        PushButton {
                            quiet: true
                            glyph: "edit"
                            tip: qsTr("Edit %1").arg(variableRow.name)
                            opacity: rowHover.hovered || activeFocus ? 1 : Style.muted
                            onClicked: variableSheet.edit(variableRow.index, variableRow.name,
                                                          variableRow.modelData.value, variableRow.on)
                        }
                        PushButton {
                            quiet: true
                            glyph: "close"
                            tip: qsTr("Remove %1").arg(variableRow.name)
                            opacity: rowHover.hovered || activeFocus ? 1 : Style.muted
                            onClicked: card.setVariables(card.launch.withoutVariable(card.environment, variableRow.index))
                        }
                    }
                }
            }
        },
        MessageLine {
            readonly property string problem: card.launch.problems(card.environment)

            visible: problem !== ""
            text: problem
            tone: "warn"
        }
    ]

    VariableSheet {
        id: variableSheet

        objectName: "variableSheet"
        launch: card.launch
        onSaved: (index, name, value, enabled) => card.setVariables(
            card.launch.withVariable(card.environment, index, name, value, enabled))
    }
    GamescopeSheet {
        id: gamescopeSheet

        objectName: "gamescopeSheet"
        launch: card.launch
        wrapper: card.wrapper
        screen: card.screen
        onApplied: text => card.setWrapper(text)
    }
}
