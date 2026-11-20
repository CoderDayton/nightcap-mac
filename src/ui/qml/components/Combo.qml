// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

T.ComboBox {
    id: combo

    property var options: []
    property string current: ""
    property string name: ""
    property string detail: ""
    signal picked(string value)

    function sync() {
        combo.currentIndex = combo.indexOfValue(combo.current)
    }

    implicitWidth: 220
    implicitHeight: Style.control
    leftPadding: Style.unit * 2.5
    rightPadding: Style.unit * 7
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
        size: 14
        color: Kirigami.Theme.textColor
        opacity: Style.muted
    }

    background: Rectangle {
        radius: Style.radiusSmall
        color: Qt.alpha(Kirigami.Theme.textColor, combo.hovered ? Style.hover : Style.fill)
        border.width: combo.visualFocus ? 2 : 1
        border.color: combo.visualFocus ? Kirigami.Theme.highlightColor
            : Qt.alpha(Kirigami.Theme.textColor, Style.hairline)
    }

    delegate: QQC2.ItemDelegate {
        id: option

        required property var modelData
        required property int index

        width: ListView.view.width
        text: option.modelData.label
        font.pixelSize: Style.textBody
        highlighted: combo.highlightedIndex === option.index
    }

    popup: QQC2.Popup {
        y: combo.height + 2
        width: Math.max(combo.width, 180)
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
