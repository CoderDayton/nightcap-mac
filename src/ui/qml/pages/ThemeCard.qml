// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Dialogs
import QtQuick.Layouts
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

// The themes as tiles, each a small drawing of the launcher in its colors, and under them the accent as swatches.
// The accent's row stays hidden: the swatches set it.
SettingsCard {
    id: card

    component ThemeTile: T.AbstractButton {
        id: base

        property bool current: false
    }

    // A round color to pick; the chosen one is ringed and checked.
    component AccentSwatch: T.AbstractButton {
        id: swatch

        property color fill
        property bool current: false

        function flash() {
            pulse.restart()
        }

        implicitWidth: Style.px(26)
        implicitHeight: Style.px(26)
        Accessible.role: Accessible.RadioButton
        Accessible.checkable: true
        Accessible.checked: swatch.current
        Keys.onReturnPressed: swatch.clicked()
        Keys.onEnterPressed: swatch.clicked()

        background: Rectangle {
            radius: width / 2
            color: "transparent"
            border.width: swatch.current || swatch.visualFocus ? 2 : 0
            border.color: swatch.visualFocus ? Kirigami.Theme.highlightColor : Kirigami.Theme.textColor

            Rectangle {
                id: dot

                anchors.centerIn: parent
                width: parent.width - (swatch.current || swatch.visualFocus ? 8 : swatch.hovered ? 2 : 4)
                height: width
                radius: width / 2
                color: swatch.fill
                border.width: 1
                border.color: Qt.alpha(Kirigami.Theme.textColor, Style.hairline)

                Behavior on width {
                    NumberAnimation {
                        duration: Style.fast
                    }
                }
            }
            SequentialAnimation {
                id: pulse

                NumberAnimation { target: dot; property: "scale"; to: 1.25; duration: Style.fast }
                PauseAnimation { duration: 300 }
                NumberAnimation { target: dot; property: "scale"; to: 1; duration: 500; easing.type: Easing.OutCubic }
            }
        }
    }

    readonly property ThemeController themes: card.backend.theme
    readonly property string currentName: card.themes.themes.find(entry => entry.id === card.themes.current)?.name ?? ""
    // What a tile shows for the moment between a theme going and its tile being removed.
    readonly property var blankTheme: ({ id: "", name: "", by: "", user: false, thumb: "", window: "transparent",
            card: "transparent", text: "transparent", accent: "transparent" })
    readonly property alias nameDialog: nameSheet
    readonly property alias deleteDialog: deleteAsk
    readonly property alias updateDialog: updateAsk
    // A picked color that is none of the swatches.
    readonly property bool customAccent: card.themes.accent !== ""
        && !card.themes.accents.some(entry => entry.color === card.themes.accent)

    // The window as it looks now, taken before the sheet opens over it.
    function saveLook() {
        nameSheet.ask("save", "", card.currentName, card.themes.captureWindow(card.Window.window))
    }

    // Light or dark ink, whichever reads on `color`.
    function inkOn(color: color): color {
        const light = 0.2126 * color.r + 0.7152 * color.g + 0.0722 * color.b
        return light > 0.6 ? "#1f1f23" : "#fcfcfc"
    }

    hiddenKeys: ["launcher.accent"]
    lead: [
        Flow {
            id: tiles

            Layout.fillWidth: true
            Layout.topMargin: Style.unit * 2
            Layout.bottomMargin: Style.unit * 2
            spacing: Style.unit * 3
            Accessible.role: Accessible.List
            Accessible.name: qsTr("Themes")

            Repeater {
                // A count, so new colors redraw the tiles rather than rebuilding them and dropping keyboard focus.
                model: card.themes.themes.length

                ThemeTile {
                    id: tile

                    required property int index
                    readonly property var modelData: card.themes.themes[tile.index] ?? card.blankTheme
                    readonly property bool pictured: String(tile.modelData.thumb ?? "") !== ""

                    current: card.themes.current === tile.modelData.id

                    objectName: "theme_" + tile.modelData.id
                    width: Style.px(148)
                    height: thumb.height + label.implicitHeight + Style.unit * 4
                    Accessible.role: Accessible.RadioButton
                    Accessible.name: qsTr("Theme: %1").arg(tile.modelData.name)
                    Accessible.checkable: true
                    Accessible.checked: tile.current
                    Keys.onReturnPressed: tile.clicked()
                    Keys.onEnterPressed: tile.clicked()
                    Keys.onMenuPressed: {
                        if (tile.modelData.user)
                            menu.open()
                    }
                    onClicked: card.themes.choose(tile.modelData.id)

                    background: Rectangle {
                        radius: Style.radius
                        color: Qt.alpha(Kirigami.Theme.textColor, tile.hovered && !tile.current ? Style.fill : 0)
                        border.width: tile.current || tile.visualFocus ? 2 : 1
                        border.color: tile.current || tile.visualFocus ? Kirigami.Theme.highlightColor
                            : Qt.alpha(Kirigami.Theme.textColor, Style.hairline)

                        Behavior on color {
                            ColorAnimation {
                                duration: Style.fast
                            }
                        }
                    }

                    // The launcher in miniature: sidebar with the current page marked, and two cards.
                    Rectangle {
                        id: thumb

                        x: 3
                        y: 3
                        width: tile.width - 6
                        height: Math.round(width * 0.58)
                        radius: Style.radius - 2
                        color: tile.pictured ? "transparent" : tile.modelData.window
                        clip: true

                        // A saved theme's picture of the launcher wearing it, corners already rounded.
                        Image {
                            anchors.fill: parent
                            visible: tile.pictured
                            source: tile.pictured ? tile.modelData.thumb : ""
                            sourceSize: Qt.size(320, 186)
                            fillMode: Image.PreserveAspectCrop
                            asynchronous: true
                            cache: false
                        }
                        Rectangle {
                            visible: !tile.pictured
                            width: Math.round(parent.width * 0.3)
                            height: parent.height
                            color: Qt.tint(tile.modelData.window, Qt.alpha(tile.modelData.text, 0.04))

                            Column {
                                x: Style.unit * 1.5
                                y: Style.unit * 2
                                spacing: Style.unit * 1.5

                                Repeater {
                                    model: 4

                                    Rectangle {
                                        id: entry

                                        required property int index

                                        width: Math.round(thumb.width * 0.3) - Style.unit * 3
                                        height: Style.unit * 1.5
                                        radius: height / 2
                                        color: entry.index === 1 ? Qt.alpha(tile.modelData.accent, 0.7)
                                            : Qt.alpha(tile.modelData.text, 0.22)
                                    }
                                }
                            }
                        }
                        Column {
                            id: minis

                            visible: !tile.pictured
                            x: Math.round(parent.width * 0.3) + Style.unit * 2
                            y: Style.unit * 2
                            width: parent.width - x - Style.unit * 2
                            spacing: Style.unit * 1.5

                            Repeater {
                                model: 2

                                Rectangle {
                                    id: mini

                                    required property int index

                                    width: minis.width
                                    height: mini.index === 0 ? Style.unit * 7 : Style.unit * 5
                                    radius: Style.unit
                                    color: tile.modelData.card
                                    border.width: 1
                                    border.color: Qt.alpha(tile.modelData.text, 0.08)

                                    Rectangle {
                                        x: Style.unit * 1.5
                                        y: Style.unit * 1.5
                                        width: parent.width * 0.45
                                        height: Style.unit
                                        radius: height / 2
                                        color: Qt.alpha(tile.modelData.text, 0.5)
                                    }
                                    Rectangle {
                                        visible: mini.index === 0
                                        anchors.right: parent.right
                                        anchors.rightMargin: Style.unit * 1.5
                                        anchors.bottom: parent.bottom
                                        anchors.bottomMargin: Style.unit * 1.5
                                        width: Style.unit * 4
                                        height: Style.unit * 2
                                        radius: height / 2
                                        color: tile.modelData.accent
                                    }
                                }
                            }
                        }
                    }
                    // A saved theme's menu, on its picture; out of the way until the tile is pointed at or chosen.
                    Rectangle {
                        z: 2
                        visible: tile.modelData.user
                        opacity: tile.hovered || tile.current || more.visualFocus || menu.opened ? 1 : 0
                        anchors.right: thumb.right
                        anchors.top: thumb.top
                        anchors.margins: Style.unit
                        width: more.implicitWidth
                        height: more.implicitHeight
                        radius: Style.radiusSmall
                        color: Qt.alpha(Kirigami.Theme.backgroundColor, 0.88)

                        Behavior on opacity {
                            NumberAnimation {
                                duration: Style.fast
                            }
                        }

                        PushButton {
                            id: more

                            objectName: "themeMenu_" + tile.modelData.id
                            anchors.fill: parent
                            implicitWidth: Style.px(24)
                            implicitHeight: Style.px(24)
                            quiet: true
                            glyph: "more"
                            tip: qsTr("More for %1").arg(tile.modelData.name)
                            // The window as it is before the menu covers it, in case the theme is updated.
                            property var shot
                            onClicked: {
                                more.shot = card.themes.captureWindow(card.Window.window)
                                menu.open()
                            }

                            ActionMenu {
                                id: menu

                                objectName: "themeMenuPopup"
                                name: more.tip

                                MenuEntry {
                                    text: qsTr("Update…")
                                    onChosen: {
                                        updateAsk.themeId = tile.modelData.id
                                        updateAsk.themeName = tile.modelData.name
                                        updateAsk.shot = more.shot
                                        updateAsk.open()
                                    }
                                }
                                MenuEntry {
                                    text: qsTr("Rename…")
                                    onChosen: nameSheet.ask("rename", tile.modelData.id, tile.modelData.name, undefined)
                                }
                                MenuEntry {
                                    danger: true
                                    text: qsTr("Delete…")
                                    onChosen: {
                                        deleteAsk.themeId = tile.modelData.id
                                        deleteAsk.themeName = tile.modelData.name
                                        deleteAsk.open()
                                    }
                                }
                            }
                        }
                    }
                    ColumnLayout {
                        id: label

                        x: Style.unit * 2.5
                        y: thumb.y + thumb.height + Style.unit * 1.5
                        width: tile.width - Style.unit * 5
                        spacing: 0

                        Words {
                            Layout.fillWidth: true
                            text: tile.modelData.name
                            font.weight: tile.current ? Font.DemiBold : Font.Normal
                            elide: Text.ElideRight
                        }
                        Words {
                            Layout.fillWidth: true
                            text: tile.modelData.by
                            font.pixelSize: Style.textSmall
                            color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
                            elide: Text.ElideRight
                        }
                    }
                }
            }
            // Keeps the look as it is now as a theme of its own.
            ThemeTile {
                id: saveTile

                objectName: "themeSave"
                width: Style.px(148)
                height: slot.height + saveLabel.implicitHeight + Style.unit * 4
                Accessible.role: Accessible.Button
                Accessible.name: qsTr("Save the current look as a theme")
                Keys.onReturnPressed: saveTile.clicked()
                Keys.onEnterPressed: saveTile.clicked()
                onClicked: card.saveLook()

                background: Rectangle {
                    radius: Style.radius
                    color: Qt.alpha(Kirigami.Theme.textColor, saveTile.hovered ? Style.fill : 0)
                    border.width: saveTile.visualFocus ? 2 : 1
                    border.color: saveTile.visualFocus ? Kirigami.Theme.highlightColor
                        : Qt.alpha(Kirigami.Theme.textColor, Style.hairline)
                }

                Rectangle {
                    id: slot

                    x: 3
                    y: 3
                    width: saveTile.width - 6
                    height: Math.round(width * 0.58)
                    radius: Style.radius - 2
                    color: Qt.alpha(Kirigami.Theme.textColor, saveTile.hovered ? 0.07 : 0.035)

                    Glyph {
                        anchors.centerIn: parent
                        name: "plus"
                        size: 18
                        color: Qt.alpha(Kirigami.Theme.textColor, saveTile.hovered ? 0.9 : Style.muted)
                    }
                }
                ColumnLayout {
                    id: saveLabel

                    x: Style.unit * 2.5
                    y: slot.y + slot.height + Style.unit * 1.5
                    width: saveTile.width - Style.unit * 5
                    spacing: 0

                    Words {
                        Layout.fillWidth: true
                        text: qsTr("Save current look")
                        elide: Text.ElideRight
                    }
                    Words {
                        Layout.fillWidth: true
                        text: qsTr("As a new theme")
                        font.pixelSize: Style.textSmall
                        color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
                        elide: Text.ElideRight
                    }
                }
            }
        },
        MessageLine {
            objectName: "themeProblem"
            visible: card.themes.problem !== ""
            text: card.themes.problem
            tone: "bad"
            dismissible: true
            onDismissed: card.themes.dismissProblem()
        },
        RowLayout {
            id: accentRow

            // Stands in for the hidden accent row when a search hit flashes it.
            readonly property string rowKey: "launcher.accent"

            function flash() {
                for (const child of swatches.children) {
                    const swatch = child as AccentSwatch
                    if (swatch !== null && swatch.current)
                        swatch.flash()
                }
            }

            Layout.fillWidth: true
            Layout.bottomMargin: Style.unit
            spacing: Style.unit * 4

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0

                Words {
                    Layout.fillWidth: true
                    text: qsTr("Accent")
                }
                Words {
                    Layout.fillWidth: true
                    text: qsTr("Play, the current page and switches")
                    font.pixelSize: Style.textSmall
                    color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
                    elide: Text.ElideRight
                }
            }
            Row {
                id: swatches

                spacing: Style.unit * 1.5
                Accessible.role: Accessible.List
                Accessible.name: qsTr("Accent")

                AccentSwatch {
                    objectName: "accent_theme"
                    fill: card.themes.themeAccent
                    current: card.themes.accent === ""
                    Accessible.name: qsTr("Accent: the theme's own")
                    onClicked: card.themes.chooseAccent("")
                }
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 1
                    height: Style.px(16)
                    color: Qt.alpha(Kirigami.Theme.textColor, Style.hairline)
                }
                Repeater {
                    model: card.themes.accents

                    AccentSwatch {
                        id: preset

                        required property var modelData

                        objectName: "accent_" + preset.modelData.name.toLowerCase()
                        fill: preset.modelData.color
                        current: card.themes.accent === preset.modelData.color
                        Accessible.name: qsTr("Accent: %1").arg(preset.modelData.name)
                        onClicked: card.themes.chooseAccent(preset.modelData.color)

                        Glyph {
                            anchors.centerIn: parent
                            visible: preset.current
                            name: "check"
                            size: 12
                            color: card.inkOn(preset.fill)
                        }
                    }
                }
                AccentSwatch {
                    id: custom

                    objectName: "accent_custom"
                    fill: card.customAccent ? card.themes.accent : "transparent"
                    current: card.customAccent
                    Accessible.name: card.customAccent ? qsTr("Accent: %1, pick another").arg(card.themes.accent)
                        : qsTr("Accent: pick a color")
                    onClicked: picker.active = true

                    Glyph {
                        anchors.centerIn: parent
                        name: card.customAccent ? "edit" : "plus"
                        size: 12
                        color: card.customAccent ? card.inkOn(custom.fill) : Kirigami.Theme.textColor
                    }
                }
            }
            // Made on first use: the dialog's own controls cost memory the launcher only needs while picking.
            Loader {
                id: picker

                objectName: "accentPicker"
                active: false
                sourceComponent: ColorDialog {
                    title: qsTr("Accent color")
                    selectedColor: card.themes.accent !== "" ? card.themes.accent : card.themes.themeAccent
                    onAccepted: card.themes.chooseAccent(selectedColor.toString())
                    Component.onCompleted: open()
                    // Keyboard focus goes back to the swatch that opened the dialog.
                    onVisibleChanged: {
                        if (visible)
                            return
                        card.Window.window?.requestActivate()
                        custom.forceActiveFocus(Qt.OtherFocusReason)
                        // Later, so the dialog is not destroyed inside its own handler.
                        Qt.callLater(() => picker.active = false)
                    }

                }
            }
        }
    ]

    Sheet {
        id: nameSheet

        property string mode: "save"
        property string themeId: ""
        property var shot
        property string problem: ""

        function ask(mode: string, id: string, name: string, shot: var) {
            nameSheet.mode = mode
            nameSheet.themeId = id
            nameSheet.shot = shot
            nameSheet.problem = ""
            nameField.value = name
            nameField.text = name
            nameSheet.open()
        }
        function accept() {
            const done = nameSheet.mode === "save" ? card.themes.saveAs(nameField.text, nameSheet.shot) !== ""
                : card.themes.rename(nameSheet.themeId, nameField.text)
            if (done) {
                nameSheet.close()
                return
            }
            // Said here, beside the name, rather than on the card behind the sheet.
            nameSheet.problem = card.themes.problem
            card.themes.dismissProblem()
        }

        objectName: "themeNameSheet"
        heading: nameSheet.mode === "save" ? qsTr("Save as Theme") : qsTr("Rename Theme")
        onOpened: {
            nameField.forceActiveFocus()
            nameField.selectAll()
        }
        onClosed: nameSheet.shot = undefined

        Words {
            Layout.fillWidth: true
            visible: nameSheet.mode === "save"
            text: qsTr("Keeps the background, glass, corners and accent as they are now, so you can come back to them or share them.")
            wrapMode: Text.Wrap
            opacity: 0.85
        }
        Field {
            id: nameField

            objectName: "themeName"
            Layout.fillWidth: true
            name: qsTr("Theme name")
            maximumLength: 48
            invalid: nameSheet.problem !== ""
            onAccepted: nameSheet.accept()
            onTextEdited: nameSheet.problem = ""
        }
        NoteLabel {
            visible: nameSheet.problem !== ""
            text: nameSheet.problem
            Accessible.role: Accessible.AlertMessage
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: Style.unit * 2

            Item {
                Layout.fillWidth: true
            }
            PushButton {
                text: qsTr("Cancel")
                onClicked: nameSheet.close()
            }
            PushButton {
                objectName: "themeNameAccept"
                text: nameSheet.mode === "save" ? qsTr("Save") : qsTr("Rename")
                primary: true
                enabled: nameField.text.trim() !== ""
                onClicked: nameSheet.accept()
            }
        }
    }
    Ask {
        id: updateAsk

        property string themeId: ""
        property string themeName: ""
        property var shot

        objectName: "themeUpdateAsk"
        heading: qsTr("Update “%1”?").arg(updateAsk.themeName)
        text: qsTr("The theme takes on the look you have now.")
        acceptText: qsTr("Update")
        onAccepted: card.themes.update(updateAsk.themeId, updateAsk.shot)
    }
    Ask {
        id: deleteAsk

        property string themeId: ""
        property string themeName: ""

        objectName: "themeDeleteAsk"
        heading: qsTr("Delete “%1”?").arg(deleteAsk.themeName)
        text: qsTr("Your settings stay as they are.")
        acceptText: qsTr("Delete")
        destructive: true
        onAccepted: card.themes.remove(deleteAsk.themeId)
    }
}
