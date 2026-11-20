// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

ColumnLayout {
    id: empty

    property string glyph: ""
    property string heading: ""
    property string text: ""
    property string actionText: ""
    signal triggered

    spacing: Style.unit * 2
    Accessible.role: Accessible.Grouping
    Accessible.name: empty.heading
    Accessible.description: empty.text

    Glyph {
        Layout.alignment: Qt.AlignHCenter
        visible: empty.glyph !== ""
        name: empty.glyph
        size: 32
        color: Kirigami.Theme.textColor
        opacity: Style.dim
    }
    Words {
        Layout.fillWidth: true
        text: empty.heading
        font.pixelSize: Style.textTitle
        font.weight: Font.DemiBold
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
    }
    Words {
        Layout.fillWidth: true
        text: empty.text
        opacity: Style.muted
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
    }
    PushButton {
        Layout.alignment: Qt.AlignHCenter
        Layout.topMargin: Style.unit * 2
        visible: empty.actionText !== ""
        text: empty.actionText
        onClicked: empty.triggered()
    }
}
