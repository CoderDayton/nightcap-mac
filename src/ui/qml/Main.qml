// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

QQC2.ApplicationWindow {
    id: window

    required property Backend backend
    property int page: 0
    readonly property bool ready: window.backend.config.ready
    readonly property bool typing: (window.activeFocusItem as TextInput) !== null
        || (window.activeFocusItem as TextEdit) !== null

    readonly property bool unsaved: window.backend.fflags.dirty

    function goTo(index: int) {
        if (index < 0 || index >= window.backend.pages.count || index === window.page)
            return
        if (window.unsaved && window.backend.pages.value(window.page, "kind") === "flags") {
            guard.target = index
            guard.open()
            return
        }
        window.page = index
    }
    function reveal(index: int, cardId: string, key: string) {
        window.goTo(index)
        const slot = slots.itemAt(index) as PageSlot
        if (slot !== null)
            Qt.callLater(slot.reveal, cardId, key)
    }

    title: qsTr("Nightcap Settings")
    width: Style.px(1040)
    height: Style.px(760)
    minimumWidth: 640
    minimumHeight: 560
    visible: true
    color: Kirigami.Theme.backgroundColor
    Kirigami.Theme.colorSet: Kirigami.Theme.Window
    Kirigami.Theme.inherit: false

    onActiveChanged: {
        if (window.active)
            window.backend.activate()
    }
    onClosing: close => {
        window.backend.config.flush()
        if (!window.unsaved)
            return
        close.accepted = false
        guard.target = -1
        guard.open()
    }
    Component.onCompleted: window.backend.start()

    Repeater {
        model: window.ready ? window.backend.pages.count : 0

        Item {
            id: key

            required property int index

            Shortcut {
                sequences: ["Ctrl+" + (key.index + 1)]
                onActivated: window.goTo(key.index)
            }
        }
    }
    Shortcut {
        sequences: [StandardKey.Undo]
        enabled: !window.typing && window.backend.config.canUndo
        onActivated: window.backend.config.undo()
    }
    Shortcut {
        sequences: [StandardKey.Redo]
        enabled: !window.typing && window.backend.config.canRedo
        onActivated: window.backend.config.redo()
    }
    Shortcut {
        sequences: [StandardKey.Find]
        enabled: window.ready
        onActivated: search.open()
    }
    Shortcut {
        sequences: [StandardKey.Quit]
        onActivated: window.close()
    }

    ClickAway {
        target: window
    }

    SearchSheet {
        id: search

        objectName: "search"

        index: window.backend.search
        onChosen: (page, card, key) => window.reveal(page, card, key)
    }
    AboutSheet {
        id: about

        objectName: "about"

        app: window.backend.app
        updates: window.backend.updates
        desktop: window.backend.desktop
    }
    Ask {
        id: guard

        property int target: -1

        objectName: "discardGuard"

        heading: qsTr("Discard changes?")
        text: qsTr("Your changes to your flags are not saved.")
        acceptText: qsTr("Discard")
        rejectText: qsTr("Keep Editing")
        destructive: true
        onAccepted: {
            window.backend.fflags.discard()
            if (guard.target >= 0)
                window.page = guard.target
            else
                window.close()
        }
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        SideBar {
            objectName: "sideBar"
            Layout.fillHeight: true
            pages: window.backend.pages
            launch: window.backend.launch
            restart: window.backend.restart
            current: window.page
            pagesShown: window.ready
            compact: window.width < Style.px(820)
            room: window.width
            onPicked: index => window.goTo(index)
            onSearchRequested: search.open()
            onAboutRequested: about.open()
        }
        // The status and restart bars sit under the pages only, not the sidebar.
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            StackLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                currentIndex: window.ready ? window.page : window.backend.pages.count

                Repeater {
                    id: slots

                    model: window.ready ? window.backend.pages : null

                    PageSlot {
                        backend: window.backend
                        current: window.page
                    }
                }
                Loader {
                    active: !window.ready
                    sourceComponent: ProblemPage {
                        backend: window.backend
                    }
                }
            }
            StatusStrip {
                Layout.fillWidth: true
                backend: window.backend
            }
            FooterBar {
                Layout.fillWidth: true
                visible: window.backend.restart.visible
                text: window.backend.restart.text
                error: window.backend.restart.error
                busy: window.backend.restart.restarting
                onErrorDismissed: window.backend.restart.dismissError()

                PushButton {
                    primary: true
                    enabled: window.backend.restart.canRestart
                    text: qsTr("Restart Nightcap")
                    tip: qsTr("Closes the game and starts it again with the new settings")
                    onClicked: window.backend.restart.restart()
                }
            }
        }
    }
}
