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
    // The card's own switch is off, which says enough.
    property bool quietReason: false
    property string rowKey: row.item?.key ?? ""
    // A subsection title shown above this row; `first` drops the divider at the top of a card.
    property string heading: ""
    property bool first: false
    // Set on the top row of a column that has other rows above it in the card.
    property bool under: false
    default property alias content: slot.data
    readonly property bool active: row.item === null || row.item.active
    // On/off rows flip from their label too, as a checkbox's label does.
    readonly property bool flipsFromLabel: row.item !== null
        && (row.item.switchable || row.item.kind === SettingItem.Toggle)
    readonly property string blocked: row.item?.conflict ?? ""
    readonly property string message: !row.active && !row.quietReason ? row.item.inactiveReason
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

    Rectangle {
        // Between a row and what's above it; a heading brings its own line.
        visible: row.heading === "" && (row.y > 0 || row.under)
        width: parent.width
        height: 1
        color: Qt.alpha(Kirigami.Theme.textColor, Style.divider)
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
                color: Qt.alpha(Kirigami.Theme.textColor, Style.divider)
            }
            Words {
                Layout.fillWidth: true
                Layout.topMargin: row.first ? Style.unit * 2 : Style.unit * 4
                Layout.bottomMargin: Style.unit
                text: row.heading
                font.pixelSize: Style.textSmall
                font.weight: Font.DemiBold
                color: Style.accentInk
                elide: Text.ElideRight
                Accessible.role: Accessible.Heading
            }
        }

        // Name with its description under it on the left; the reset, then the control, at the right edge.
        RowLayout {
            Layout.fillWidth: true
            Layout.minimumHeight: Style.row
            spacing: Style.unit * 3

            ColumnLayout {
                Layout.fillWidth: !row.fill
                Layout.preferredWidth: row.fill ? Style.label : -1
                Layout.maximumWidth: row.fill ? Style.label : -1
                Layout.minimumWidth: 0
                Layout.topMargin: Style.unit * 1.5
                Layout.bottomMargin: Style.unit * 1.5
                spacing: 1

                RowLayout {
                    Layout.fillWidth: true
                    spacing: Style.unit

                    Words {
                        id: labelText

                        objectName: "rowLabel"

                        // Its text, or what's left beside the "?" so a long label elides instead of overlapping it.
                        Layout.preferredWidth: implicitWidth
                        Layout.minimumWidth: 0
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
                NoteLabel {
                    visible: row.message !== ""
                    text: row.message
                }
            }
            // Beside its control, its space kept when hidden so the controls never shift.
            PushButton {
                readonly property bool shown: row.item !== null && row.item.changed
                    && row.item.kind !== SettingItem.Action

                objectName: "reset"
                visible: row.item !== null && row.item.kind !== SettingItem.Action
                enabled: shown
                opacity: !shown ? 0 : hover.hovered || activeFocus ? 1 : Style.muted
                Accessible.ignored: !shown
                quiet: true
                glyph: "reset"
                tip: qsTr("Reset %1 to its default").arg(row.label)
                onClicked: row.item.reset()
            }
            // A switch is narrower than the common control width; this keeps its reset in the same column as
            // every other row's.
            Item {
                visible: !row.fill && slot.compact && row.item !== null && row.item.kind !== SettingItem.Action
                // Less the row's spacing, which this item adds once more.
                Layout.preferredWidth: Math.max(0, Style.field - slot.implicitWidth - Style.unit * 3)
            }
            RowLayout {
                id: slot

                // Switches and buttons keep their own width at the edge; other controls get a common width so
                // they line up.
                readonly property bool compact: row.item !== null
                    ? row.item.kind === SettingItem.Toggle || row.item.kind === SettingItem.Action || row.item.switchable
                    : Array.from(slot.children).every(child => child instanceof Toggle || child instanceof PushButton)

                Layout.fillWidth: row.fill
                Layout.preferredWidth: row.fill ? -1 : slot.compact ? slot.implicitWidth
                    : Math.max(Style.field, slot.implicitWidth)
                spacing: Style.unit * 2
                enabled: row.active && row.blocked === ""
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
