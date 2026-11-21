// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Item {
    id: strip

    required property Backend backend
    property bool shown: false

    implicitHeight: strip.shown ? 36 : 0
    clip: true

    Behavior on implicitHeight {
        NumberAnimation {
            duration: Style.normal
            easing.type: Easing.OutCubic
        }
    }

    Connections {
        target: strip.backend
        function onStatusChanged() {
            strip.shown = strip.backend.status !== ""
            if (strip.shown)
                hide.restart()
        }
    }

    Timer {
        id: hide

        interval: Style.statusSeconds * 1000
        onTriggered: strip.shown = false
    }

    Rectangle {
        anchors.fill: parent
        color: Qt.alpha(Kirigami.Theme.positiveTextColor, 0.08)

        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            height: 1
            color: Qt.alpha(Kirigami.Theme.positiveTextColor, 0.35)
        }
    }

    RowLayout {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.leftMargin: Style.page
        anchors.rightMargin: Style.page
        height: Style.px(36)
        spacing: Style.unit * 2

        Glyph {
            name: "check"
            size: 15
            color: Kirigami.Theme.positiveTextColor
        }
        Words {
            Layout.fillWidth: true
            text: strip.backend.status
            font.pixelSize: Style.textBody
            elide: Text.ElideRight
            Accessible.role: Accessible.StatusBar
            Accessible.name: text
        }
        LinkButton {
            visible: strip.backend.statusUndo && strip.backend.config.canUndo
            enabled: strip.shown
            text: qsTr("Undo")
            detail: qsTr("Undo the last change (Ctrl+Z)")
            onClicked: strip.backend.config.undo()
        }
    }
}
