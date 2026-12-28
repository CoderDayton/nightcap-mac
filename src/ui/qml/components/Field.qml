// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

T.TextField {
    id: field

    property string value: ""
    property string name: ""
    property string detail: ""
    property bool mono: false
    property bool invalid: false
    // A unit shown inside the box at its end, such as fps.
    property string suffix: ""
    // Room kept at the end of the box for a button placed there.
    property real trailing: 0
    readonly property bool edited: field.text !== field.value
    signal committed(string text)

    function flush() {
        if (field.edited)
            field.committed(field.text)
    }
    function revert() {
        field.text = field.value
    }

    hoverEnabled: true
    implicitWidth: Style.px(220)
    implicitHeight: Style.control
    leftPadding: Style.unit * 2.5
    rightPadding: Style.unit * 2.5 + (field.suffix !== "" ? unitText.implicitWidth + Style.unit * 1.5 : 0) + field.trailing
    verticalAlignment: TextInput.AlignVCenter
    horizontalAlignment: TextInput.AlignLeft
    text: field.value
    font.pixelSize: Style.textBody
    font.family: field.mono ? "monospace" : Kirigami.Theme.defaultFont.family
    color: Kirigami.Theme.textColor
    selectionColor: Kirigami.Theme.highlightColor
    selectedTextColor: Kirigami.Theme.highlightedTextColor
    // A disabled field fades as a whole; its placeholder keeps its strength so it stays readable.
    placeholderTextColor: Qt.alpha(Kirigami.Theme.textColor, field.enabled ? 0.5 : 0.5 / Style.dim)
    selectByMouse: true
    opacity: field.enabled ? 1 : Style.dim
    Accessible.name: field.name
    Accessible.description: field.detail

    onValueChanged: field.text = field.value
    onAccepted: field.flush()
    onActiveFocusChanged: {
        if (!field.activeFocus)
            field.flush()
    }
    Keys.onEscapePressed: event => {
        event.accepted = field.edited
        field.revert()
    }

    Text {
        anchors.fill: parent
        anchors.leftMargin: field.leftPadding
        anchors.rightMargin: field.rightPadding
        visible: field.text === "" && field.preeditText === ""
        text: field.placeholderText
        font: field.font
        color: field.placeholderTextColor
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }

    Text {
        id: unitText

        anchors.right: parent.right
        anchors.rightMargin: Style.unit * 2.5 + field.trailing
        anchors.verticalCenter: parent.verticalCenter
        visible: field.suffix !== ""
        text: field.suffix
        font.pixelSize: Style.textSmall
        color: Qt.alpha(Kirigami.Theme.textColor, 0.6)
    }

    background: Rectangle {
        radius: Style.radiusSmall
        color: Qt.alpha(Kirigami.Theme.textColor, field.activeFocus ? 0.02 : Style.fill)
        border.width: field.activeFocus ? 2 : 1
        border.color: field.invalid ? Kirigami.Theme.negativeTextColor
            : field.activeFocus ? Kirigami.Theme.highlightColor
            : Qt.alpha(Kirigami.Theme.textColor, field.hovered ? 0.26 : Style.hairline)

        Behavior on border.color {
            ColorAnimation {
                duration: Style.fast
            }
        }
    }
}
