// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

QQC2.Popup {
    id: menu

    default property alias entries: column.data
    property string name: ""

    x: (menu.parent?.width ?? 0) - menu.width
    y: (menu.parent?.height ?? 0) + Style.unit
    margins: Style.unit * 2
    padding: Style.unit
    focus: true
    closePolicy: QQC2.Popup.CloseOnEscape | QQC2.Popup.CloseOnPressOutsideParent
    Component.onCompleted: {
        for (const child of column.children)
            (child as MenuEntry)?.chosen.connect(menu.close)
    }

    background: Rectangle {
        radius: Style.radius
        color: Kirigami.Theme.backgroundColor
        border.width: 1
        border.color: Qt.alpha(Kirigami.Theme.textColor, 0.2)
    }

    contentItem: ColumnLayout {
        id: column

        spacing: 0
        Accessible.role: Accessible.PopupMenu
        Accessible.name: menu.name
    }
}
