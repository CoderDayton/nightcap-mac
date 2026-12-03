// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Sheet {
    id: sheet

    property FFlagsController fflags: null
    property string problem: ""

    function accept() {
        const result = sheet.fflags.applyText(editor.text)
        if (result.ok) {
            sheet.close()
            return
        }
        sheet.problem = result.message
        if (result.position !== undefined)
            editor.cursorPosition = result.position
        editor.forceActiveFocus()
    }

    heading: qsTr("Edit “%1” as Text").arg(sheet.fflags.preset)
    preferredWidth: Style.px(520)
    onAboutToShow: {
        sheet.problem = ""
        editor.text = sheet.fflags.text()
    }
    onOpened: editor.forceActiveFocus()

    Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: Math.max(Style.unit * 30, Math.min(editor.implicitHeight + Style.unit * 4,
                                                                    (sheet.parent?.height ?? 600) * 0.6))
        radius: Style.radiusSmall
        color: Qt.alpha(Kirigami.Theme.textColor, Style.fill)
        border.width: editor.activeFocus ? 2 : 1
        border.color: sheet.problem !== "" ? Kirigami.Theme.negativeTextColor
            : editor.activeFocus ? Kirigami.Theme.highlightColor : Qt.alpha(Kirigami.Theme.textColor, Style.hairline)

        Flickable {
            id: view

            anchors.fill: parent
            anchors.margins: Style.unit * 2
            clip: true
            contentWidth: width
            contentHeight: editor.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            QQC2.ScrollBar.vertical: Scroller {
                id: bar
            }

            Kirigami.WheelHandler {
                target: view
                onWheel: bar.poke()
            }

            TextEdit {
                id: editor

                width: view.width
                font.family: "monospace"
                font.pixelSize: Style.textBody
                color: Kirigami.Theme.textColor
                selectionColor: Kirigami.Theme.highlightColor
                selectedTextColor: Kirigami.Theme.highlightedTextColor
                textFormat: TextEdit.PlainText
                wrapMode: TextEdit.WrapAnywhere
                selectByMouse: true
                tabStopDistance: 28
                Accessible.name: qsTr("Flags as JSON")
                Accessible.description: sheet.problem
                onTextChanged: sheet.problem = ""
                onCursorRectangleChanged: {
                    if (cursorRectangle.y < view.contentY)
                        view.contentY = cursorRectangle.y
                    else if (cursorRectangle.y + cursorRectangle.height > view.contentY + view.height)
                        view.contentY = cursorRectangle.y + cursorRectangle.height - view.height
                }
            }
        }
    }
    MessageLine {
        visible: sheet.problem !== ""
        text: sheet.problem
        tone: "bad"
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: Style.unit * 2

        NoteLabel {
            text: qsTr("Changes are staged until you save the preset")
        }
        PushButton {
            text: qsTr("Cancel")
            onClicked: sheet.close()
        }
        PushButton {
            text: qsTr("Apply")
            primary: true
            onClicked: sheet.accept()
        }
    }
}
