// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Sheet {
    id: sheet

    required property SearchIndex index
    readonly property bool typed: field.text.trim() !== ""
    signal chosen(int page, string card, string key)

    function choose(row: int) {
        if (row < 0 || row >= list.count)
            return
        const results = sheet.index.results
        sheet.close()
        sheet.chosen(results.value(row, "page"), results.value(row, "card"), results.value(row, "key"))
    }

    name: qsTr("Search settings")
    preferredWidth: Style.px(580)
    anchors.centerIn: undefined
    x: Math.round(((sheet.parent?.width ?? 0) - sheet.width) / 2)
    y: Style.page * 3
    padding: 0
    spacing: 0
    onAboutToShow: {
        field.text = ""
        sheet.index.query = ""
    }
    onOpened: field.forceActiveFocus()

    RowLayout {
        Layout.fillWidth: true
        Layout.leftMargin: Style.unit * 4
        Layout.rightMargin: Style.unit * 3
        spacing: Style.unit * 2.5

        Glyph {
            name: "search"
            size: 18
            color: field.activeFocus ? Style.accentInk : Kirigami.Theme.textColor
            opacity: field.activeFocus ? 1 : Style.muted
        }
        Field {
            id: field

            objectName: "searchField"
            Layout.fillWidth: true
            implicitHeight: Style.px(54)
            leftPadding: 0
            rightPadding: 0
            font.pixelSize: Style.textSheet
            name: qsTr("Search settings and flags")
            placeholderText: qsTr("Search settings and flags…")
            background: null
            onTextChanged: {
                sheet.index.query = field.text
                list.currentIndex = 0
            }
            onAccepted: sheet.choose(list.currentIndex)
            Keys.onDownPressed: list.incrementCurrentIndex()
            Keys.onUpPressed: list.decrementCurrentIndex()
        }
        Keycap {
            text: qsTr("Esc")
        }
    }
    Rectangle {
        Layout.fillWidth: true
        implicitHeight: 1
        color: Qt.alpha(Kirigami.Theme.textColor, Style.hairline)
    }
    ListView {
        id: list

        Layout.fillWidth: true
        Layout.margins: Style.unit * 2
        Layout.preferredHeight: Math.min(contentHeight, Style.px(52) * 7)
        visible: list.count > 0
        clip: true
        model: sheet.index.results
        boundsBehavior: Flickable.StopAtBounds
        keyNavigationWraps: true
        highlightMoveDuration: Style.fast
        highlightResizeDuration: 0
        Accessible.role: Accessible.List
        Accessible.name: qsTr("Results")
        QQC2.ScrollBar.vertical: Scroller {
            id: bar
        }

        Kirigami.WheelHandler {
            target: list
            onWheel: bar.poke()
        }

        highlight: Rectangle {
            radius: Style.radiusSmall
            color: Qt.alpha(Kirigami.Theme.highlightColor, Style.tint)

            Rectangle {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                width: 3
                height: parent.height - Style.unit * 4
                radius: 1.5
                color: Style.accentInk
            }
        }
        delegate: SearchHit {
            width: list.width
            query: field.text
            current: list.currentIndex === index
            onClicked: sheet.choose(index)
        }
    }
    EmptyState {
        Layout.fillWidth: true
        Layout.topMargin: Style.unit * 7
        Layout.bottomMargin: Style.unit * 7
        Layout.leftMargin: Style.page
        Layout.rightMargin: Style.page
        visible: list.count === 0
        glyph: sheet.typed ? "search" : "flag"
        heading: sheet.typed ? qsTr("No matches for “%1”").arg(field.text.trim()) : qsTr("Find any setting or flag")
        text: sheet.typed ? qsTr("Try a shorter word, or the setting's key.")
            : qsTr("Type a setting's name, its key, or an FFlag's name.")
    }
    Rectangle {
        Layout.fillWidth: true
        implicitHeight: 1
        color: Qt.alpha(Kirigami.Theme.textColor, Style.hairline)
    }
    RowLayout {
        Layout.fillWidth: true
        Layout.margins: Style.unit * 3
        Layout.leftMargin: Style.unit * 4
        Layout.rightMargin: Style.unit * 4
        spacing: Style.unit * 1.5

        Keycap { text: "↑" }
        Keycap { text: "↓" }
        NoteLabel {
            Layout.fillWidth: false
            Layout.rightMargin: Style.unit * 3
            text: qsTr("Move")
        }
        Keycap { text: "↵" }
        NoteLabel {
            Layout.fillWidth: false
            text: qsTr("Open")
        }
        Item {
            Layout.fillWidth: true
        }
        NoteLabel {
            Layout.fillWidth: false
            visible: sheet.typed
            text: sheet.index.total > list.count ? qsTr("Top %1 of %2").arg(list.count).arg(sheet.index.total)
                : list.count === 1 ? qsTr("1 result") : qsTr("%1 results").arg(list.count)
        }
    }
}
