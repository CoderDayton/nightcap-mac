// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

QQC2.Popup {
    id: sheet

    property string heading: ""
    property string name: sheet.heading
    default property alias content: column.data
    property int preferredWidth: Style.px(400)

    parent: QQC2.Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(sheet.preferredWidth, (sheet.parent?.width ?? sheet.preferredWidth) - Style.page * 2)
    padding: Style.page
    spacing: Style.unit * 3
    modal: true
    focus: true
    closePolicy: QQC2.Popup.CloseOnEscape | QQC2.Popup.CloseOnPressOutside

    enter: Transition {
        NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Style.fast }
    }
    exit: Transition {
        NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Style.fast }
    }

    QQC2.Overlay.modal: Rectangle {
        color: Qt.rgba(0, 0, 0, 0.4)
    }

    background: Rectangle {
        radius: Style.radius + 2
        color: Kirigami.Theme.backgroundColor
        border.width: 1
        border.color: Qt.alpha(Kirigami.Theme.textColor, 0.2)
    }

    contentItem: ColumnLayout {
        id: column

        spacing: sheet.spacing
        Accessible.role: Accessible.Dialog
        Accessible.name: sheet.name

        Words {
            Layout.fillWidth: true
            visible: sheet.heading !== ""
            text: sheet.heading
            font.pixelSize: Style.textSheet
            font.weight: Font.DemiBold
            wrapMode: Text.Wrap
            Accessible.role: Accessible.Heading
        }
    }
}
