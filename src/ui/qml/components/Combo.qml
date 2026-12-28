// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

T.ComboBox {
    id: combo

    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }

    property var options: []
    property string current: ""
    property string name: ""
    property string detail: ""
    signal picked(string value)

    function widest(): real {
        let most = 0
        for (const option of combo.options)
            most = Math.max(most, metrics.advanceWidth(option.label), metrics.advanceWidth(option.blocked ?? ""))
        return most
    }
    function sync() {
        combo.currentIndex = combo.indexOfValue(combo.current)
    }

    implicitWidth: Math.max(Style.px(96), Math.min(Style.px(300), Math.ceil(combo.widest()) + leftPadding + rightPadding))
    implicitHeight: Style.control
    leftPadding: Style.unit * 2.5
    rightPadding: Style.px(14) + Style.unit * 4
    model: combo.options
    textRole: "label"
    valueRole: "value"
    font.pixelSize: Style.textBody
    opacity: combo.enabled ? 1 : Style.dim
    Accessible.name: combo.name
    Accessible.description: combo.detail

    onCurrentChanged: combo.sync()
    onOptionsChanged: combo.sync()
    Component.onCompleted: combo.sync()
    onActivated: {
        const wanted = combo.currentValue
        combo.sync()
        combo.picked(wanted)
    }

    FontMetrics {
        id: metrics

        font: combo.font
    }

    contentItem: Text {
        text: combo.displayText
        font: combo.font
        color: Kirigami.Theme.textColor
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }

    indicator: Glyph {
        x: combo.width - width - Style.unit * 2
        y: (combo.height - height) / 2
        name: "chevron"
        size: Style.px(14)
        color: Kirigami.Theme.textColor
        opacity: Style.muted
    }

    background: Rectangle {
        radius: Style.radiusSmall
        color: Qt.alpha(Kirigami.Theme.textColor,
                        combo.down ? Style.facePressed : combo.hovered ? Style.faceHover : Style.face)
        border.width: combo.visualFocus ? 2 : 1
        border.color: combo.visualFocus ? Kirigami.Theme.highlightColor
            : Qt.alpha(Kirigami.Theme.textColor, combo.hovered ? 0.26 : Style.hairline)

        Behavior on color {
            ColorAnimation {
                duration: Style.fast
            }
        }
        Behavior on border.color {
            ColorAnimation {
                duration: Style.fast
            }
        }
    }

    delegate: QQC2.ItemDelegate {
        id: option

        required property var modelData
        required property int index

        readonly property string blocked: option.modelData.blocked ?? ""

        width: ListView.view.width
        // A greyed choice says why underneath: it takes no hover, so a tooltip would never show.
        text: option.blocked === "" ? option.modelData.label : option.modelData.label + "\n" + option.blocked
        font.pixelSize: Style.textBody
        highlighted: combo.highlightedIndex === option.index
        enabled: option.blocked === ""
    }

    popup: QQC2.Popup {
        y: combo.height + 2
        // A long name elides in the column; the list still shows it whole.
        width: Math.max(combo.width, Style.px(140),
                        Math.min(Style.px(360), Math.ceil(combo.widest()) + combo.leftPadding + Style.unit * 6))
        margins: Style.unit * 2
        height: Math.min(contentItem.implicitHeight + topPadding + bottomPadding, 320)
        padding: 4

        contentItem: ListView {
            clip: true
            implicitHeight: contentHeight
            model: combo.delegateModel
            currentIndex: combo.highlightedIndex

            QQC2.ScrollIndicator.vertical: QQC2.ScrollIndicator {}
        }
    }
}
