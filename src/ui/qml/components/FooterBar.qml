// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Item {
    id: bar

    property string text: ""
    property string error: ""
    property bool busy: false
    default property alias actions: actionRow.data
    signal errorDismissed

    implicitHeight: bar.visible ? column.implicitHeight : 0

    Rectangle {
        anchors.fill: parent
        color: Qt.alpha(Kirigami.Theme.textColor, 0.03)

        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            height: 1
            color: Qt.alpha(Kirigami.Theme.textColor, Style.divider)
        }
    }

    ColumnLayout {
        id: column

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: Style.page
        anchors.rightMargin: Style.page
        spacing: 0

        MessageLine {
            Layout.topMargin: Style.unit * 2
            visible: bar.error !== ""
            text: bar.error
            tone: "bad"
            dismissible: true
            onDismissed: bar.errorDismissed()
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.minimumHeight: Style.px(50)
            spacing: Style.unit * 2

            QQC2.BusyIndicator {
                Layout.preferredWidth: 18
                Layout.preferredHeight: 18
                visible: bar.busy
                running: bar.busy
            }
            Words {
                Layout.fillWidth: true
                text: bar.text
                font.pixelSize: Style.textBody
                elide: Text.ElideRight
                Accessible.role: Accessible.StatusBar
                Accessible.name: text
            }
            RowLayout {
                id: actionRow

                spacing: Style.unit * 2
            }
        }
    }
}
