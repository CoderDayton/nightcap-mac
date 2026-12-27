// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Sheet {
    id: sheet

    required property Backend backend
    readonly property StudioMcpController mcp: sheet.backend.studioMcp
    property bool unfolded: false

    name: qsTr("Connect AI tools")
    preferredWidth: Style.px(440)
    // With no tool to add to, the JSON is all there is.
    onAboutToShow: sheet.unfolded = sheet.mcp.tools.length === 0
    onClosed: sheet.mcp.dismiss()

    RowLayout {
        Layout.fillWidth: true
        spacing: Style.unit * 2

        ColumnLayout {
            Layout.fillWidth: true
            spacing: Style.unit

            Words {
                Layout.fillWidth: true
                text: sheet.name
                font.pixelSize: Style.textSheet
                font.weight: Font.DemiBold
                Accessible.role: Accessible.Heading
            }
            NoteLabel {
                text: qsTr("They can read and edit the place you have open in Studio")
            }
        }
        PushButton {
            Layout.alignment: Qt.AlignTop
            quiet: true
            glyph: "close"
            tip: qsTr("Close")
            onClicked: sheet.close()
        }
    }
    ColumnLayout {
        Layout.fillWidth: true
        visible: sheet.mcp.tools.length > 0
        spacing: 0

        Repeater {
            model: sheet.mcp.tools

            delegate: CardSlice {
                id: entry

                required property string modelData
                required property int index
                readonly property bool done: sheet.mcp.added.includes(entry.modelData)

                Layout.fillWidth: true
                implicitHeight: Style.row + Style.unit * 2
                first: entry.index === 0
                last: entry.index === sheet.mcp.tools.length - 1

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: Style.card
                    anchors.rightMargin: Style.unit * 2
                    spacing: Style.unit * 2

                    Words {
                        Layout.fillWidth: true
                        text: entry.modelData
                        font.pixelSize: Style.textBody
                    }
                    PushButton {
                        objectName: "add " + entry.modelData
                        text: entry.done ? qsTr("Added") : qsTr("Add")
                        enabled: !entry.done && !sheet.mcp.busy
                        Accessible.name: qsTr("Add to %1").arg(entry.modelData)
                        onClicked: sheet.mcp.add(entry.modelData)
                    }
                }
            }
        }
    }
    MessageLine {
        visible: sheet.mcp.added.length > 0
        text: qsTr("Added for all your projects. Restart the tool to use Studio.")
        tone: "good"
    }
    MessageLine {
        visible: sheet.mcp.error !== ""
        text: sheet.mcp.error
        tone: "bad"
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: Style.unit

        PushButton {
            objectName: "otherTools"
            Layout.leftMargin: -Style.unit * 2
            quiet: true
            glyph: "chevron"
            rotation: sheet.unfolded ? 0 : -90
            tip: sheet.unfolded ? qsTr("Hide the JSON") : qsTr("Show the JSON")
            onClicked: sheet.unfolded = !sheet.unfolded
        }
        Words {
            Layout.fillWidth: true
            text: qsTr("Other tools")
            font.pixelSize: Style.textBody

            TapHandler {
                onTapped: sheet.unfolded = !sheet.unfolded
            }
        }
    }
    RowLayout {
        Layout.fillWidth: true
        visible: sheet.unfolded
        spacing: Style.unit * 2

        NoteLabel {
            text: qsTr("For Cursor and others, add this to their MCP settings")
        }
        PushButton {
            objectName: "copyMcpJson"
            text: qsTr("Copy JSON")
            onClicked: {
                sheet.backend.desktop.copy(sheet.mcp.json)
                sheet.backend.say(qsTr("Copied the JSON"))
            }
        }
    }
    Rectangle {
        Layout.fillWidth: true
        visible: sheet.unfolded
        implicitHeight: code.implicitHeight + Style.unit * 4
        radius: Style.radius
        color: Qt.alpha(Kirigami.Theme.textColor, 0.06)

        Words {
            id: code

            x: Style.unit * 2
            y: Style.unit * 2
            width: parent.width - Style.unit * 4
            text: sheet.mcp.json
            font.family: "monospace"
            font.pixelSize: Style.textSmall
            wrapMode: Text.WrapAnywhere
        }
    }
    NoteLabel {
        text: qsTr("In Studio, “Enable Studio as MCP server” has to be on, in the Assistant's settings")
    }
}
