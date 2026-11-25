// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import org.kde.kirigami as Kirigami

Item {
    id: bar

    required property RecordList pages
    property int current: 0
    property bool tabsShown: true
    // Icons only once the labelled tabs no longer fit beside the tools.
    readonly property bool compact: labelled.implicitWidth + 6 + tools.width + Style.unit * 8 > bar.width
    signal picked(int index)
    signal searchRequested
    signal aboutRequested

    implicitHeight: Style.px(52)

    Row {
        id: labelled

        visible: false
        spacing: 2

        Repeater {
            model: bar.pages

            TabPill {
                required property string title
                required glyph

                text: title
            }
        }
    }

    Rectangle {
        visible: bar.tabsShown
        x: Math.max(Style.unit * 3, Math.min((bar.width - width) / 2, tools.x - width - Style.unit * 2))
        anchors.verticalCenter: parent.verticalCenter
        width: pills.implicitWidth + 6
        height: pills.implicitHeight + 6
        radius: height / 2
        color: Qt.alpha(Kirigami.Theme.textColor, Style.fill)
        border.width: 1
        border.color: Qt.alpha(Kirigami.Theme.textColor, 0.08)
        Accessible.role: Accessible.PageTabList
        Accessible.name: qsTr("Pages")

        Row {
            id: pills

            anchors.centerIn: parent
            spacing: 2

            Repeater {
                model: bar.pages

                TabPill {
                    required property string title
                    required property int index
                    required glyph

                    text: title
                    current: bar.current === index
                    compact: bar.compact
                    shortcut: qsTr("Ctrl+%1").arg(index + 1)
                    onClicked: bar.picked(index)
                }
            }
        }
    }

    Row {
        id: tools

        anchors.right: parent.right
        anchors.rightMargin: Style.unit * 3
        anchors.verticalCenter: parent.verticalCenter
        spacing: Style.unit

        PushButton {
            visible: bar.tabsShown
            quiet: true
            glyph: "search"
            tip: qsTr("Search settings (Ctrl+F)")
            onClicked: bar.searchRequested()
        }
        PushButton {
            quiet: true
            glyph: "info"
            tip: qsTr("About Nightcap")
            onClicked: bar.aboutRequested()
        }
    }

    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: 1
        color: Qt.alpha(Kirigami.Theme.textColor, 0.1)
    }
}
