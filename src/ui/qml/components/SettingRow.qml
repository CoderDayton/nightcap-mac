// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Item {
    id: row

    property string label: ""
    property string hint: ""
    property SettingItem item: null
    property bool wide: false
    property bool fill: false
    property string rowKey: row.item?.key ?? ""
    default property alias content: slot.data
    readonly property bool active: row.item === null || row.item.active
    readonly property string blocked: row.item?.conflict ?? ""
    readonly property string message: !row.active ? row.item.inactiveReason
        : row.blocked !== "" ? row.blocked : row.hint

    function flash() {
        flashAnimation.restart()
    }

    Layout.fillWidth: true
    implicitHeight: column.implicitHeight

    Rectangle {
        id: flashFill

        anchors.fill: parent
        anchors.leftMargin: -Style.unit * 2
        anchors.rightMargin: -Style.unit * 2
        radius: Style.radiusSmall
        color: Kirigami.Theme.highlightColor
        opacity: 0

        SequentialAnimation {
            id: flashAnimation

            NumberAnimation { target: flashFill; property: "opacity"; to: 0.28; duration: Style.fast }
            PauseAnimation { duration: 500 }
            NumberAnimation { target: flashFill; property: "opacity"; to: 0; duration: 700 }
        }
    }

    HoverHandler {
        id: hover
    }

    ColumnLayout {
        id: column

        anchors.left: parent.left
        anchors.right: parent.right
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.minimumHeight: Style.row
            spacing: Style.unit * 3

            RowLayout {
                // The spacer below would otherwise make this column take a wide row's spare width.
                Layout.fillWidth: false
                Layout.preferredWidth: row.wide ? Math.max(Style.label, implicitWidth) : Style.label
                Layout.maximumWidth: row.wide ? Style.px(220) : Style.label
                spacing: Style.unit

                Words {
                    id: labelText

                    Layout.maximumWidth: parent.width - (tipMark.visible ? tipMark.width + parent.spacing : 0)
                    text: row.label
                    font.pixelSize: Style.textBody
                    elide: Text.ElideRight
                    opacity: row.enabled && row.active ? 1 : Style.dim
                    QQC2.ToolTip.visible: labelHover.hovered && (row.item?.help ?? "") !== ""
                    QQC2.ToolTip.text: row.item?.help ?? ""
                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay

                    HoverHandler {
                        id: labelHover
                    }
                }
                Glyph {
                    id: tipMark

                    // Kept open by open() for screenshots, which can't hover.
                    property bool pinned: false

                    function open() { pinned = true }
                    function close() { pinned = false }

                    objectName: "tip"
                    visible: (row.item?.tip ?? "") !== ""
                    name: "help"
                    size: 14
                    opacity: tipHover.hovered ? 1 : Style.muted
                    QQC2.ToolTip.visible: tipHover.hovered || pinned
                    QQC2.ToolTip.text: row.item?.tip ?? ""
                    QQC2.ToolTip.delay: 0

                    HoverHandler {
                        id: tipHover
                    }
                }
                Item {
                    Layout.fillWidth: true
                }
            }
            RowLayout {
                id: slot

                Layout.fillWidth: row.fill
                Layout.minimumWidth: row.fill ? -1 : Style.field
                Layout.preferredWidth: row.fill ? -1 : Math.max(Style.field, slot.implicitWidth)
                spacing: Style.unit * 2
                enabled: row.active && row.blocked === ""
            }
            PushButton {
                objectName: "reset"
                visible: row.item !== null && row.item.changed && row.item.kind !== SettingItem.Action
                opacity: hover.hovered || activeFocus ? 1 : 0.35
                quiet: true
                glyph: "reset"
                tip: qsTr("Reset %1 to its default").arg(row.label)
                onClicked: row.item.reset()
            }
            NoteLabel {
                visible: !row.fill || row.message !== ""
                text: row.message
                opacity: Style.muted
            }
        }

        MessageLine {
            visible: text !== ""
            text: row.item?.error ?? ""
            tone: "bad"
            dismissible: true
            onDismissed: row.item.dismissError()
        }
    }
}
