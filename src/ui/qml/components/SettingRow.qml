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
    property bool fill: false
    // The card already says why the row is blocked, in its own banner.
    property bool quietConflict: false
    property string rowKey: row.item?.key ?? ""
    // A subsection title shown above this row; `first` drops the divider at the top of a card.
    property string heading: ""
    property bool first: false
    default property alias content: slot.data
    readonly property bool active: row.item === null || row.item.active
    // On/off rows flip from their label too, as a checkbox's label does.
    readonly property bool flipsFromLabel: row.item !== null
        && (row.item.switchable || row.item.kind === SettingItem.Toggle)
    readonly property string blocked: row.item?.conflict ?? ""
    readonly property string message: !row.active ? row.item.inactiveReason
        : row.blocked !== "" && !row.quietConflict ? row.blocked : row.hint

    function flash() {
        flashAnimation.restart()
    }

    Layout.fillWidth: true
    implicitHeight: column.implicitHeight

    Rectangle {
        id: flashFill

        anchors.fill: parent
        anchors.topMargin: subheading.visible ? subheading.height : 0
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

        ColumnLayout {
            id: subheading

            visible: row.heading !== ""
            Layout.fillWidth: true
            spacing: 0

            Rectangle {
                visible: !row.first
                Layout.fillWidth: true
                Layout.topMargin: Style.unit * 3
                implicitHeight: 1
                color: Qt.alpha(Kirigami.Theme.textColor, Style.hairline * 0.6)
            }
            Words {
                Layout.fillWidth: true
                Layout.topMargin: row.first ? Style.unit * 2 : Style.unit * 4
                Layout.bottomMargin: Style.unit
                text: row.heading.toUpperCase()
                font.pixelSize: Style.px(11)
                font.weight: Font.DemiBold
                font.letterSpacing: 0.6
                color: Style.accentInk
                opacity: 0.85
                elide: Text.ElideRight
                Accessible.role: Accessible.Heading
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.minimumHeight: Style.row
            spacing: Style.unit * 3

            RowLayout {
                Layout.fillWidth: false
                Layout.preferredWidth: Style.label
                Layout.maximumWidth: Style.label
                spacing: Style.unit

                Words {
                    id: labelText

                    objectName: "rowLabel"

                    // Its text, or what's left beside the "?" so a long label elides instead of overlapping it.
                    Layout.preferredWidth: Math.min(implicitWidth,
                                                    Style.label - (tipMark.visible ? tipMark.implicitWidth + Style.unit : 0))
                    text: row.label
                    font.pixelSize: Style.textBody
                    elide: Text.ElideRight
                    opacity: row.enabled && row.active ? 1 : Style.dim
                    QQC2.ToolTip.visible: labelHover.hovered && (row.item?.help ?? "") !== ""
                    QQC2.ToolTip.text: row.item?.help ?? ""
                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay

                    HoverHandler {
                        id: labelHover

                        cursorShape: row.flipsFromLabel ? Qt.PointingHandCursor : Qt.ArrowCursor
                    }
                    TapHandler {
                        enabled: row.flipsFromLabel && row.enabled && row.active && row.blocked === ""
                        onTapped: {
                            if (row.item.kind === SettingItem.Toggle)
                                row.item.set(row.item.value !== true)
                            else
                                row.item.choose(row.item.choice === "on" ? "off" : "on")
                        }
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
            NoteLabel {
                visible: !row.fill || row.message !== ""
                text: row.message
                opacity: Style.muted
            }
            // At the row's end, its space kept when hidden, so resets line up and notes never shift.
            PushButton {
                readonly property bool shown: row.item !== null && row.item.changed
                    && row.item.kind !== SettingItem.Action

                objectName: "reset"
                visible: row.item !== null && row.item.kind !== SettingItem.Action
                enabled: shown
                opacity: !shown ? 0 : hover.hovered || activeFocus ? 1 : 0.35
                Accessible.ignored: !shown
                quiet: true
                glyph: "reset"
                tip: qsTr("Reset %1 to its default").arg(row.label)
                onClicked: row.item.reset()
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
