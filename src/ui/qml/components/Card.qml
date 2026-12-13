// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Rectangle {
    id: card

    property string cardId: ""
    property string title: ""
    property string subtitle: ""
    property SettingItem switchItem: null
    property alias headerItems: headerRow.data
    default property alias content: body.data
    readonly property bool on: card.switchItem === null || card.switchItem.value === true
    readonly property string blocked: card.switchItem?.conflict ?? ""
    readonly property alias body: body
    // The window color as a card carries it over a picture.
    readonly property color tone: Qt.tint(Kirigami.Theme.backgroundColor, Qt.alpha(Kirigami.Theme.textColor, Style.fill))
    readonly property bool glassy: Style.glass !== "off"

    Layout.fillWidth: true
    implicitHeight: column.implicitHeight
    radius: Style.radius
    color: card.glassy ? "transparent"
        : Style.overPicture ? Qt.alpha(card.tone, Style.surface)
        : Qt.alpha(Kirigami.Theme.textColor, Style.fill)
    border.width: card.glassy ? 0 : 1
    border.color: Qt.alpha(Kirigami.Theme.textColor, Style.hairline)
    Accessible.role: Accessible.Grouping
    Accessible.name: card.title
    Accessible.description: card.subtitle

    // A second sheet on the window's glass, which already frosts what lies under it: the card's usual lift and its rim.
    Loader {
        anchors.fill: parent
        active: card.glassy
        sourceComponent: Glass {
            objectName: "glass"
            radius: card.radius
            opacity: Style.windowFill
            tint: Qt.alpha(Kirigami.Theme.textColor, Style.fill)
            edge: Style.glassEdge
        }
    }

    ColumnLayout {
        id: column

        anchors.left: parent.left
        anchors.right: parent.right
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: Style.card
            Layout.rightMargin: Style.card
            Layout.topMargin: Style.unit * 4
            Layout.bottomMargin: Style.unit * 4
            spacing: Style.unit * 2

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 3

                Words {
                    Layout.fillWidth: true
                    text: card.title
                    font.pixelSize: Style.textHeading
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }
                Words {
                    Layout.fillWidth: true
                    visible: card.subtitle !== ""
                    text: card.subtitle
                    font.pixelSize: Style.textSmall
                    opacity: Style.muted
                    wrapMode: Text.Wrap
                }
            }
            RowLayout {
                id: headerRow

                Layout.alignment: Qt.AlignVCenter
                spacing: Style.unit * 1.5
            }
            // The card's own on/off; the banner above the card says why it's blocked. The tip hangs on the
            // Loader, which stays enabled, so it still shows the reason while the switch is disabled.
            Loader {
                Layout.alignment: Qt.AlignVCenter
                active: card.switchItem !== null
                visible: active
                QQC2.ToolTip.visible: active && switchHover.hovered
                QQC2.ToolTip.text: !active ? ""
                    : card.switchItem.active ? card.switchItem.label : card.switchItem.inactiveReason
                QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                sourceComponent: SettingControl {
                    setting: card.switchItem
                    enabled: card.switchItem.active && card.blocked === ""
                }

                HoverHandler {
                    id: switchHover
                }
            }
        }

        MessageLine {
            Layout.fillWidth: true
            Layout.leftMargin: Style.card
            Layout.rightMargin: Style.card
            Layout.bottomMargin: Style.unit * 2
            visible: text !== ""
            text: card.switchItem?.error ?? ""
            tone: "bad"
            dismissible: true
            onDismissed: card.switchItem.dismissError()
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.leftMargin: Style.card
            Layout.rightMargin: Style.card
            visible: body.visibleChildren.length > 0
            implicitHeight: 1
            color: Qt.alpha(Kirigami.Theme.textColor, Style.hairline)
        }

        ColumnLayout {
            id: body

            Layout.fillWidth: true
            Layout.leftMargin: Style.card
            Layout.rightMargin: Style.card
            Layout.topMargin: visibleChildren.length > 0 ? Style.unit * 2 : 0
            Layout.bottomMargin: visibleChildren.length > 0 ? Style.unit * 3 : 0
            spacing: 0
            enabled: card.on
        }
    }
}
