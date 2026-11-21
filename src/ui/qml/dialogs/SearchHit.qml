// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

T.AbstractButton {
    id: hit

    required property string title
    required property string detail
    required property string where
    required property int index
    property bool current: false

    implicitHeight: Style.px(46)
    focusPolicy: Qt.NoFocus
    Accessible.role: Accessible.ListItem
    Accessible.name: hit.title
    Accessible.description: hit.detail !== "" ? qsTr("%1. In %2").arg(hit.detail).arg(hit.where)
                                              : qsTr("In %1").arg(hit.where)

    background: Rectangle {
        radius: Style.radiusSmall
        color: hit.current ? Qt.alpha(Kirigami.Theme.highlightColor, Style.tint)
            : Qt.alpha(Kirigami.Theme.textColor, hit.hovered ? Style.hover : 0)
    }

    contentItem: RowLayout {
        spacing: Style.unit * 2

        ColumnLayout {
            Layout.fillWidth: true
            Layout.leftMargin: Style.unit * 2.5
            spacing: 0

            Words {
                Layout.fillWidth: true
                text: hit.title
                elide: Text.ElideRight
            }
            NoteLabel {
                visible: hit.detail !== ""
                text: hit.detail
                maximumLineCount: 1
            }
        }
        Chip {
            Layout.rightMargin: Style.unit * 2.5
            text: hit.where
        }
    }
}
