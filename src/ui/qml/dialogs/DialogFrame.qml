// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Window {
    id: frame

    required property DialogSession session
    property string glyph: "alert"
    property color accent: column.Kirigami.Theme.negativeTextColor
    property string role: "alert"
    default property alias content: extra.data
    property alias below: belowColumn.data
    property alias actions: actionRow.data

    title: qsTr("Nightcap")
    flags: Qt.Dialog
    width: Style.px(460)
    height: column.implicitHeight
    minimumWidth: Style.px(460)
    maximumWidth: Style.px(460)
    minimumHeight: column.implicitHeight
    maximumHeight: column.implicitHeight
    color: column.Kirigami.Theme.backgroundColor

    onClosing: frame.session.close()

    Connections {
        target: frame.session
        function onShow() {
            frame.show()
            frame.raise()
            frame.requestActivate()
        }
        function onHide() {
            frame.hide()
        }
    }

    Shortcut {
        sequences: [StandardKey.Cancel]
        onActivated: frame.session.close()
    }

    ColumnLayout {
        id: column

        anchors.left: parent.left
        anchors.right: parent.right
        spacing: 0
        Accessible.role: frame.role === "alert" ? Accessible.AlertMessage : Accessible.Dialog
        Accessible.name: frame.session.heading
        Accessible.description: frame.session.body

        RowLayout {
            Layout.fillWidth: true
            Layout.margins: Style.page
            Layout.bottomMargin: 0
            spacing: Style.card

            Rectangle {
                Layout.alignment: Qt.AlignTop
                implicitWidth: 36
                implicitHeight: 36
                radius: 18
                color: Qt.alpha(frame.accent, Style.tint)

                Glyph {
                    anchors.centerIn: parent
                    name: frame.glyph
                    size: 18
                    color: frame.accent
                }
            }

            ColumnLayout {
                id: extra

                Layout.fillWidth: true
                spacing: Style.unit * 1.5

                Words {
                    Layout.fillWidth: true
                    text: frame.session.heading
                    font.pixelSize: Style.textSheet
                    font.weight: Font.DemiBold
                    wrapMode: Text.Wrap
                }
                Words {
                    Layout.fillWidth: true
                    text: frame.session.body
                    wrapMode: Text.Wrap
                    lineHeight: 1.25
                    opacity: 0.85
                }
            }
        }

        ColumnLayout {
            id: belowColumn

            Layout.fillWidth: true
            Layout.leftMargin: Style.page
            Layout.rightMargin: Style.page
            spacing: 0
        }

        RowLayout {
            id: actionRow

            Layout.fillWidth: true
            Layout.margins: Style.page
            Layout.topMargin: Style.card
            Layout.bottomMargin: Style.card
            spacing: Style.unit * 2
        }
    }
}
