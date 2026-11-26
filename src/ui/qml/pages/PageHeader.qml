// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// A page's icon, title and one-line summary.
RowLayout {
    id: header

    property string glyph: ""
    property string title: ""
    property string subtitle: ""

    spacing: Style.unit * 3.5

    Rectangle {
        visible: header.glyph !== ""
        Layout.alignment: Qt.AlignTop
        implicitWidth: Style.px(40)
        implicitHeight: Style.px(40)
        radius: Style.radius
        color: Qt.alpha(Kirigami.Theme.highlightColor, 0.2)
        border.width: 1
        border.color: Qt.alpha(Kirigami.Theme.highlightColor, 0.45)
        Accessible.ignored: true

        Glyph {
            anchors.centerIn: parent
            name: header.glyph
            size: 22
            color: Style.accentInk
        }
    }
    ColumnLayout {
        Layout.fillWidth: true
        spacing: 2

        Words {
            text: header.title
            font.pixelSize: Style.textTitle
            font.weight: Font.Bold
            Accessible.role: Accessible.Heading
        }
        Words {
            Layout.fillWidth: true
            visible: header.subtitle !== ""
            text: header.subtitle
            font.pixelSize: Style.textBody
            opacity: Style.muted
            wrapMode: Text.Wrap
        }
    }
}
