// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// Studio's side: the AI tools that can work in the open place.
Flickable {
    id: page

    required property Backend backend
    readonly property StudioMcpController mcp: page.backend.studioMcp
    readonly property int gutter: Math.max(Style.page, (page.width - Style.content) / 2)
    readonly property bool windowActive: page.Window.active

    // The tools' settings can change outside the launcher, so they're read again on every return.
    onVisibleChanged: {
        if (page.visible)
            page.mcp.refresh()
        else
            page.mcp.dismiss()
    }
    onWindowActiveChanged: {
        if (page.visible && page.windowActive)
            page.mcp.refresh()
    }

    contentWidth: width
    contentHeight: column.implicitHeight + Style.page * 2
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    QQC2.ScrollBar.vertical: Scroller {}

    ColumnLayout {
        id: column

        x: page.gutter
        y: Style.page
        width: page.width - page.gutter * 2
        spacing: Style.unit * 3

        PageHeader {
            Layout.fillWidth: true
            Layout.bottomMargin: Style.unit * 2
            glyph: "plug"
            title: qsTr("AI tools")
            subtitle: qsTr("Let them read and edit the place you have open in Studio")
        }
        Card {
            visible: page.mcp.tools.length > 0
            title: qsTr("Your tools")
            subtitle: qsTr("Adds Studio for all your projects")

            Repeater {
                model: page.mcp.tools

                SettingRow {
                    id: tool

                    required property string modelData
                    readonly property bool added: page.mcp.added.includes(tool.modelData)
                    readonly property bool touched: page.mcp.touched.includes(tool.modelData)
                    readonly property bool busy: page.mcp.busy === tool.modelData

                    label: tool.modelData
                    hint: tool.touched
                        ? (tool.added ? qsTr("Added. Restart it to use Studio") : qsTr("Removed. Restart it to finish"))
                        : tool.added ? qsTr("Added") : qsTr("Not added")

                    PushButton {
                        objectName: "change " + tool.modelData
                        Layout.preferredWidth: Style.px(96)
                        danger: tool.added
                        enabled: page.mcp.busy === ""
                        text: tool.busy ? (tool.added ? qsTr("Removing…") : qsTr("Adding…"))
                                        : tool.added ? qsTr("Remove") : qsTr("Add")
                        Accessible.name: tool.added ? qsTr("Remove from %1").arg(tool.modelData)
                                                    : qsTr("Add to %1").arg(tool.modelData)
                        onClicked: tool.added ? page.mcp.remove(tool.modelData) : page.mcp.add(tool.modelData)
                    }
                }
            }
            MessageLine {
                Layout.fillWidth: true
                visible: page.mcp.error !== ""
                text: page.mcp.error
                tone: "bad"
            }
        }
        Card {
            title: qsTr("Other tools")
            subtitle: qsTr("Cursor and anything else that takes JSON")
            headerItems: PushButton {
                objectName: "copyMcpJson"
                text: qsTr("Copy JSON")
                onClicked: {
                    page.backend.desktop.copy(page.mcp.json)
                    page.backend.say(qsTr("Copied the JSON"))
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.topMargin: Style.unit
                implicitHeight: code.implicitHeight + Style.unit * 6
                radius: Style.radiusSmall
                color: Qt.alpha(Kirigami.Theme.textColor, 0.05)

                TextEdit {
                    id: code

                    objectName: "mcpJson"
                    x: Style.unit * 3
                    y: Style.unit * 3
                    width: parent.width - Style.unit * 6
                    text: page.mcp.json
                    textFormat: TextEdit.PlainText
                    font.family: "monospace"
                    font.pixelSize: Style.textSmall
                    color: Kirigami.Theme.textColor
                    selectionColor: Kirigami.Theme.highlightColor
                    selectedTextColor: Kirigami.Theme.highlightedTextColor
                    wrapMode: TextEdit.WrapAnywhere
                    readOnly: true
                    selectByMouse: true
                    Accessible.name: qsTr("The JSON")
                }
            }
        }
        NoteLabel {
            text: qsTr("In Studio, “Enable Studio as MCP server” has to be on, in the Assistant's settings")
        }
    }
}
