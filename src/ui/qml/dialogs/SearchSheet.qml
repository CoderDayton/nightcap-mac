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
    signal chosen(int page, string card, string key)

    function choose(row: int) {
        if (row < 0 || row >= list.count)
            return
        const results = sheet.index.results
        sheet.close()
        sheet.chosen(results.value(row, "page"), results.value(row, "card"), results.value(row, "key"))
    }

    name: qsTr("Search settings")
    preferredWidth: Style.px(480)
    anchors.centerIn: undefined
    x: Math.round(((sheet.parent?.width ?? 0) - sheet.width) / 2)
    y: Style.page * 3
    padding: Style.unit * 3
    onAboutToShow: {
        field.text = ""
        sheet.index.query = ""
    }
    onOpened: field.forceActiveFocus()

    Field {
        id: field

        Layout.fillWidth: true
        name: qsTr("Search settings and flags")
        placeholderText: qsTr("Search settings and flags…")
        onTextEdited: {
            sheet.index.query = field.text
            list.currentIndex = 0
        }
        onAccepted: sheet.choose(list.currentIndex)
        Keys.onDownPressed: list.incrementCurrentIndex()
        Keys.onUpPressed: list.decrementCurrentIndex()
    }
    ListView {
        id: list

        Layout.fillWidth: true
        Layout.preferredHeight: Math.min(contentHeight, Style.px(46) * 7)
        visible: list.count > 0
        clip: true
        model: sheet.index.results
        boundsBehavior: Flickable.StopAtBounds
        keyNavigationWraps: true
        Accessible.role: Accessible.List
        Accessible.name: qsTr("Results")
        QQC2.ScrollBar.vertical: QQC2.ScrollBar {}

        Kirigami.WheelHandler {
            target: list
        }

        delegate: SearchHit {
            width: list.width
            current: list.currentIndex === index
            onClicked: sheet.choose(index)
        }
    }
    NoteLabel {
        visible: list.count === 0
        horizontalAlignment: Text.AlignHCenter
        text: field.text.trim() === "" ? qsTr("Type the name of a setting or a flag")
            : qsTr("No Results. Try another word.")
    }
}
