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
    required property string pageIcon
    required property int index
    property string query: ""
    property bool current: false

    // The title as styled text with each typed word marked in the accent.
    function marked(text: string): string {
        const escape = c => c === "&" ? "&amp;" : c === "<" ? "&lt;" : c === ">" ? "&gt;" : c
        const lower = text.toLowerCase()
        const on = new Array(text.length).fill(false)
        if (lower.length === text.length) {
            for (const word of hit.query.toLowerCase().split(/\s+/)) {
                if (word === "")
                    continue
                for (let at = lower.indexOf(word); at >= 0; at = lower.indexOf(word, at + word.length))
                    on.fill(true, at, at + word.length)
            }
        }
        let out = ""
        for (let i = 0; i < text.length; ++i) {
            if (on[i] && !on[i - 1])
                out += "<font color=\"" + Style.accentInk + "\"><b>"
            out += escape(text[i])
            if (on[i] && !on[i + 1])
                out += "</b></font>"
        }
        return out
    }

    implicitHeight: Style.px(52)
    focusPolicy: Qt.NoFocus
    Accessible.role: Accessible.ListItem
    Accessible.name: hit.title
    Accessible.description: hit.detail !== "" ? qsTr("%1. In %2").arg(hit.detail).arg(hit.where)
                                              : qsTr("In %1").arg(hit.where)

    background: Rectangle {
        radius: Style.radiusSmall
        color: Qt.alpha(Kirigami.Theme.textColor, hit.hovered && !hit.current ? Style.fill : 0)
    }

    contentItem: RowLayout {
        spacing: Style.unit * 3

        Rectangle {
            Layout.leftMargin: Style.unit * 2.5
            implicitWidth: Style.px(32)
            implicitHeight: Style.px(32)
            radius: Style.radiusSmall
            color: hit.current ? Qt.alpha(Kirigami.Theme.highlightColor, 0.24) : Qt.alpha(Kirigami.Theme.textColor, Style.fill)
            border.width: 1
            border.color: hit.current ? "transparent" : Qt.alpha(Kirigami.Theme.textColor, 0.08)

            Glyph {
                anchors.centerIn: parent
                name: hit.pageIcon
                color: hit.current ? Style.accentInk : Kirigami.Theme.textColor
                opacity: hit.current ? 1 : Style.muted
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: Style.px(2)

            Words {
                Layout.fillWidth: true
                text: hit.marked(hit.title)
                textFormat: Text.StyledText
                font.weight: Font.Medium
                elide: Text.ElideRight
            }
            NoteLabel {
                text: hit.detail !== "" ? hit.detail : hit.where
                maximumLineCount: 1
            }
        }
        Words {
            Layout.maximumWidth: Style.px(170)
            visible: hit.detail !== ""
            text: hit.where
            font.pixelSize: Style.textSmall
            opacity: Style.dim
            elide: Text.ElideRight
        }
        Keycap {
            Layout.rightMargin: Style.unit * 2.5
            text: "↵"
            opacity: hit.current ? 1 : 0
        }
    }
}
