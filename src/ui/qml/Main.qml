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
    // "home" or "settings": what --launcher and --settings asked for.
    property string startPage: "home"
    // "home", "servers", "experiences", "aitools", or "" while settings page `page` shows.
    property string view: window.startPage === "home" ? "home" : ""
    property int page: 0
    // "player" or "studio": which app the dock, Home and the sidebar are for.
    readonly property string side: window.backend.side
    // The pages whose settings Studio reads, or that are the launcher's own.
    readonly property var studioPages: ["graphics", "network", "appearance", "launcher", "system"]
    readonly property bool ready: window.backend.config.ready
    readonly property bool typing: (window.activeFocusItem as TextInput) !== null
        || (window.activeFocusItem as TextEdit) !== null

    readonly property bool unsaved: window.backend.fflags.dirty
    // Set once the user agreed to stop an update by closing.
    property bool closeWhileUpdating: false
    // Set by a real quit, so the tray doesn't keep the launcher instead.
    property bool quitting: false

    // Ours over the page area, with resize edges, unless launcher.system_title_bar asks for the desktop's.
    readonly property bool ownTitleBar: {
        const item = window.ready ? window.backend.config.item("launcher.system_title_bar") : null
        return item === null || item.value !== true
    }

    // launcher.corner_radius, only on our own frame and not while it fills the screen.
    readonly property int cornerRadius: {
        const item = window.ready ? window.backend.config.item("launcher.corner_radius") : null
        const whole = window.visibility === Window.Maximized || window.visibility === Window.FullScreen
        return item === null || !window.ownTitleBar || whole ? 0 : Style.px(item.number)
    }
    // Glass: switched on, on a desktop that can blur behind the window.
    readonly property bool glassOn: {
        const item = window.ready ? window.backend.config.item("launcher.blur_desktop") : null
        return window.backend.desktopBlur && item !== null && item.value === true
    }
    // launcher.window_opacity, for the backgrounds; text and controls stay solid. At least half solid, unless Glass
    // blurs what shows through.
    readonly property real fill: {
        const item = window.ready ? window.backend.config.item("launcher.window_opacity") : null
        return item === null ? 1 : Math.max(Style.opacityFloor / 100, Math.min(1, item.number / 100))
    }

    // launcher.background_scene's choice, or empty without the Scene background.
    readonly property string sceneName: {
        const kind = window.ready ? window.backend.config.item("launcher.background") : null
        const which = window.ready ? window.backend.config.item("launcher.background_scene") : null
        if (kind === null || which === null || kind.choice !== "scene")
            return ""
        return which.choice
    }
    // A picture or a scene shows under the launcher's own background.
    readonly property bool underlay: backdrop.visible || scene.status === Loader.Ready
    // A moving background moves while the window is on screen, focused or not, and the game isn't running.
    readonly property bool moving: window.visibility !== Window.Minimized
        && window.visibility !== Window.Hidden && !window.backend.restart.running && !window.backend.launch.starting

    // A scene chosen while the window draws on the CPU. Qt picks the renderer once per process, so the launcher reopens
    // on the GPU, back on this card; not while that would stop a download, an update, a game's start or a waiting join.
    readonly property bool needsGpu: {
        const renderer = window.ready ? window.backend.config.item("launcher.renderer") : null
        return window.sceneName !== "" && window.backend.scenes && renderer !== null && renderer.choice !== "cpu"
            && GraphicsInfo.api === GraphicsInfo.Software && !window.backend.gpuFailed
    }
    readonly property bool canReopen: !window.backend.updates.downloading
        && !window.backend.nightcapUpdates.installing && !window.backend.studio.updates.downloading
        && !window.backend.launch.starting
        && !window.backend.pendingJoin
    // The card a reopened launcher shows again, once the pages are ready.
    property string returnCard: window.backend.reopened.card ?? ""

    Connections {
        target: window.backend.config
        function onSaved(keys: list<string>, needsRestart: bool) {
            const asked = keys.some(key => ["launcher.background", "launcher.background_scene",
                "launcher.renderer"].includes(key))
            if (asked && window.needsGpu && window.canReopen && !window.unsaved) {
                window.backend.config.flush()
                // The Background card saves one key at a time; a theme saves several at once.
                const card = keys.length > 1 ? "launcher_theme" : "launcher_background"
                window.backend.reopen(card, window.width, window.height,
                    window.visibility === Window.Maximized)
            }
        }
    }
    function returnToCard() {
        if (!window.ready || window.returnCard === "")
            return
        const card = window.returnCard
        window.returnCard = ""
        Qt.callLater(window.revealCard, card)
    }
    readonly property bool onStudioPage:
        window.studioPages.includes(window.backend.pages.value(window.page, "pageId"))
    // --settings opens the first page, which the Studio side may not have.
    function startOnStudioPage() {
        const pages = window.backend.pages
        for (let page = 0; page < pages.count; ++page) {
            if (window.studioPages.includes(pages.value(page, "pageId"))) {
                window.page = page
                return
            }
        }
    }
    onReadyChanged: {
        if (window.ready && window.view === "" && window.side === "studio" && !window.onStudioPage)
            window.startOnStudioPage()
        window.fitSide()
        window.returnToCard()
    }

    // How solid the page area, sidebar and dock are. Over a picture or scene they lay the launcher's own background
    // on it at launcher.background_dim, so the window keeps its look with what's behind showing through.
    readonly property real panelFill: {
        const dim = window.ready ? window.backend.config.item("launcher.background_dim") : null
        return window.underlay && dim !== null ? window.fill * dim.number / 100 : window.fill
    }

    Binding {
        target: Style
        property: "textSize"
        value: {
            const item = window.ready ? window.backend.config.item("launcher.text_size") : null
            return item === null ? 1 : item.number / 100
        }
    }

    // A shown window keeps the desktop's frame until its next resize, so map it again to switch at once.
    function reframe() {
        const state = window.visibility
        window.hide()
        // Not window.show(): this file's show(view) switches pages and would leave the window hidden.
        if (state === Window.Maximized)
            window.showMaximized()
        else if (state === Window.FullScreen)
            window.showFullScreen()
        else
            window.visible = true
    }
    onOwnTitleBarChanged: {
        if (window.visible)
            Qt.callLater(window.reframe)
    }

    readonly property bool leavingFlags: window.view === "" && window.unsaved
        && window.backend.pages.value(window.page, "kind") === "flags"

    function goTo(index: int) {
        if (index < 0 || index >= window.backend.pages.count || (index === window.page && window.view === ""))
            return
        if (index !== window.page && window.leavingFlags) {
            window.askToDiscard(index, "", "")
            return
        }
        window.view = ""
        window.page = index
    }
    function show(view: string) {
        if (view === window.view)
            return
        if (window.leavingFlags) {
            window.askToDiscard(window.page, view, "")
            return
        }
        window.view = view
    }
    function askToDiscard(page: int, view: string, side: string) {
        guard.target = page
        guard.targetView = view
        guard.targetSide = side
        guard.open()
    }
    function switchSide(side: string) {
        // Studio's side has no flags page, so it opens on Home.
        if (side === "studio" && window.leavingFlags) {
            window.askToDiscard(window.page, "home", side)
            return
        }
        window.backend.side = side
        window.fitSide()
    }
    // Leaves a view the side doesn't have for Home.
    function fitSide() {
        const studioView = window.view === "experiences" || window.view === "aitools"
        const kept = window.view === "home" || window.side === "player" && !studioView
            || window.side === "studio" && studioView
            || window.view === "" && window.onStudioPage
        if (!kept)
            window.show("home")
    }
    function reveal(index: int, cardId: string, key: string) {
        window.goTo(index)
        const slot = slots.itemAt(index) as PageSlot
        if (slot !== null)
            Qt.callLater(slot.reveal, cardId, key)
    }

    function revealCard(cardId: string) {
        const pages = window.backend.pages
        for (let page = 0; page < pages.count; ++page) {
            const cards = pages.value(page, window.side === "studio" ? "studioCards" : "cards") as RecordList
            for (let card = 0; cards !== null && card < cards.count; ++card) {
                if (cards.value(card, "cardId") === cardId) {
                    window.reveal(page, cardId, "")
                    return
                }
            }
        }
    }

    // "Page — App", as KDE apps name their windows.
    title: qsTr("%1 — Nightcap").arg(window.view === "home" ? qsTr("Home")
        : window.view === "servers" ? qsTr("Servers")
        : window.view === "experiences" ? qsTr("Experiences")
        : window.view === "aitools" ? qsTr("MCP")
        : window.backend.pages.value(window.page, "title"))
    width: Style.px(1040)
    height: Style.px(760)
    minimumWidth: 640
    minimumHeight: 560
    flags: window.ownTitleBar ? Qt.Window | Qt.FramelessWindowHint : Qt.Window
    visible: true
    color: "transparent"
    background: null
    Kirigami.Theme.colorSet: Kirigami.Theme.Window
    Kirigami.Theme.inherit: false

    onActiveChanged: {
        if (window.active)
            window.backend.activate()
    }
    onClosing: close => {
        window.backend.config.flush()
        window.quitting = false
        // Unsaved flags ask first, so stopping an update never discards them unasked.
        if (window.unsaved) {
            close.accepted = false
            window.askToDiscard(-1, "", "")
            return
        }
        if (window.closeWhileUpdating) {
            window.closeWhileUpdating = false
            return
        }
        if (window.backend.updates.downloading || window.backend.studio.updates.downloading
                || window.backend.nightcapUpdates.installing) {
            close.accepted = false
            updatingGuard.open()
        }
    }
    onViewChanged: {
        if (window.view === "servers")
            serversSlot.visited = true
    }
    Component.onCompleted: {
        const back = window.backend.reopened
        // Opens at a size that suits the text, then keeps it. Assigning drops the bindings on width and height, so a
        // later Text size or desktop font can't resize the window, or lay it out smaller than the desktop's tile.
        const sized = !back.maximized && back.width > 0 && back.height > 0
        window.width = sized ? back.width : Style.px(1040)
        window.height = sized ? back.height : Style.px(760)
        if (back.maximized)
            window.showMaximized()
        window.backend.start()
        window.returnToCard()
    }

    Binding {
        target: window.backend.servers
        property: "watching"
        value: window.view !== "" && window.visibility !== Window.Minimized && window.visibility !== Window.Hidden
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
        onActivated: {
            window.quitting = true
            window.close()
        }
    }
    Shortcut {
        sequence: "Ctrl+1"
        onActivated: window.switchSide("player")
    }
    Shortcut {
        sequence: "Ctrl+2"
        onActivated: window.switchSide("studio")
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
    Binding {
        target: window.backend.search
        property: "studio"
        value: window.side === "studio"
    }
    // Studio's side finds only the pages its sidebar shows.
    Binding {
        target: window.backend.search
        property: "pages"
        value: {
            const shown = []
            if (window.side === "studio") {
                for (let page = 0; page < window.backend.pages.count; ++page) {
                    if (window.studioPages.includes(window.backend.pages.value(page, "pageId")))
                        shown.push(page)
                }
            }
            return shown
        }
    }
    AboutSheet {
        id: about

        objectName: "about"

        app: window.backend.app
        updates: window.backend.updates
        desktop: window.backend.desktop
    }
    Ask {
        id: updatingGuard

        objectName: "updatingGuard"
        heading: qsTr("Stop the update?")
        text: window.backend.updates.downloading
            ? qsTr("Closing stops the Roblox download. It starts again the next time the launcher opens.")
            : window.backend.studio.updates.downloading
            ? (window.backend.studio.installed === "" ? qsTr("Closing stops the Roblox Studio download.")
                : qsTr("Closing stops the Roblox Studio download. It starts again the next time the launcher opens."))
            : qsTr("Closing stops the Nightcap update. It starts again the next time the launcher opens.")
        acceptText: qsTr("Close Anyway")
        rejectText: qsTr("Keep Updating")
        destructive: true
        onAccepted: {
            window.closeWhileUpdating = true
            window.quitting = true
            window.close()
        }
    }
    Ask {
        id: guard

        property int target: -1
        property string targetView: ""
        property string targetSide: ""

        objectName: "discardGuard"

        heading: qsTr("Discard changes?")
        text: qsTr("Your changes to your flags are not saved.")
        acceptText: qsTr("Discard")
        rejectText: qsTr("Keep Editing")
        destructive: true
        onAccepted: {
            window.backend.fflags.discard()
            if (guard.target >= 0) {
                window.view = guard.targetView
                window.page = guard.target
                if (guard.targetSide !== "")
                    window.backend.side = guard.targetSide
            } else {
                window.quitting = true
                window.close()
            }
        }
    }

    Binding {
        target: window.backend.background
        property: "playing"
        value: window.moving
    }
    Binding {
        target: Style
        property: "overPicture"
        value: window.underlay
    }

    Binding {
        target: Style
        property: "opacityFloor"
        value: {
            const item = window.ready ? window.backend.config.item("launcher.window_opacity") : null
            return window.glassOn && item !== null ? item.minimum : 50
        }
    }
    // Glass: the desktop blurs what shows through the window below full opacity, in the window's rounded shape.
    DesktopBlur {
        target: window
        radius: window.cornerRadius
        enabled: window.glassOn && window.fill < 1
    }

    // The window's own color around a picture shown at Fit.
    Rectangle {
        objectName: "windowBase"
        anchors.fill: parent
        visible: backdrop.visible && window.backend.background.fits
        radius: window.cornerRadius
        color: Qt.alpha(Kirigami.Theme.backgroundColor, window.fill)
    }
    // A chosen picture lies behind the whole window, under the launcher's own background.
    Backdrop {
        id: backdrop

        objectName: "backdrop"
        anchors.fill: parent
        visible: window.backend.background.shown
        controller: window.backend.background
        radius: window.cornerRadius
        opacity: window.fill
    }
    // A chosen scene, in the picture's place. Shaders need the GPU renderer, picked when the launcher opens; the window's
    // own renderer says which it got.
    Loader {
        id: scene

        objectName: "scene"
        anchors.fill: parent
        active: window.sceneName !== "" && window.backend.scenes && GraphicsInfo.api !== GraphicsInfo.Software
            && GraphicsInfo.api !== GraphicsInfo.Unknown
        sourceComponent: Scene {
            scene: window.sceneName
            playing: window.moving
            radius: window.cornerRadius
            opacity: window.fill
        }
    }
    // The page area's background. The sidebar and dock draw their own, so none stack when see-through.
    Rectangle {
        id: pageArea

        anchors.fill: parent
        anchors.leftMargin: sideBar.width
        anchors.bottomMargin: dock.height
        topRightRadius: window.cornerRadius
        color: Qt.alpha(Kirigami.Theme.backgroundColor, window.panelFill)
    }
    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            SideBar {
                id: sideBar

                objectName: "sideBar"
                Layout.fillHeight: true
                fill: window.panelFill
                topLeftRadius: window.cornerRadius
                pages: window.backend.pages
                iconSource: (window.side === "studio" ? window.backend.studioIcon : window.backend.appIcon).source
                version: window.backend.nightcapUpdates.version
                view: window.view
                current: window.page
                pagesShown: window.ready
                side: window.side
                only: window.side === "studio" ? window.studioPages : []
                compact: window.width < Style.px(820)
                room: window.width
                onPicked: index => window.goTo(index)
                onHomeRequested: window.show("home")
                onServersRequested: window.show("servers")
                onExperiencesRequested: window.show("experiences")
                onAiToolsRequested: window.show("aitools")
                onSearchRequested: search.open()
                onAboutRequested: about.open()
            }
            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                // The title bar and the update banner float over the page area. Home runs under them; the other pages
                // start below.
                Item {
                    Layout.fillWidth: true
                    Layout.fillHeight: true

                    StackLayout {
                        id: stack

                        anchors.fill: parent
                        anchors.topMargin: window.view === "home" ? 0
                            : (window.ownTitleBar ? titleBar.height : 0) + (updateBanner.status !== "" ? updateBanner.height : 0)
                        // Home, Servers, Experiences, AI tools, the settings pages, then the page that says why config.yaml
                        // can't be read.
                        currentIndex: window.view === "home" ? 0
                            : window.view === "servers" ? 1
                            : window.view === "experiences" ? 2
                            : window.view === "aitools" ? 3
                            : window.ready ? 4 + window.page
                            : 4 + window.backend.pages.count
                        // A new page fades in.
                        onCurrentIndexChanged: pageFade.restart()

                        NumberAnimation {
                            id: pageFade

                            target: stack
                            property: "opacity"
                            from: 0
                            to: 1
                            duration: Style.fast
                        }

                        HomePage {
                            objectName: "home"
                            backend: window.backend
                            side: window.side
                            topInset: window.ownTitleBar ? titleBar.height : 0
                            onAllServersRequested: window.show("servers")
                            onAllExperiencesRequested: window.show("experiences")
                        }
                        Loader {
                            id: serversSlot

                            // Loaded the first time Servers shows, then kept.
                            property bool visited: false

                            active: serversSlot.visited
                            sourceComponent: ServersPage {
                                objectName: "servers"
                                backend: window.backend
                            }
                        }
                        ExperiencesPage {
                            objectName: "experiencesPage"
                            backend: window.backend
                        }
                        AiToolsPage {
                            objectName: "aiToolsPage"
                            backend: window.backend
                        }
                        Repeater {
                            id: slots

                            model: window.ready ? window.backend.pages : null

                            PageSlot {
                                backend: window.backend
                                current: window.view === "" ? window.page : -1
                                studio: window.side === "studio"
                            }
                        }
                        Loader {
                            active: !window.ready
                            sourceComponent: ProblemPage {
                                backend: window.backend
                            }
                        }
                    }
                    UpdateBanner {
                        id: updateBanner

                        objectName: "updateBanner"
                        anchors.left: parent.left
                        anchors.right: parent.right
                        y: window.ownTitleBar ? titleBar.height : 0
                        backend: window.backend
                        side: window.side
                        roblox: window.view === "home"
                        narrow: window.width < Style.px(820)
                        onOpenUpdates: window.revealCard("updates")
                    }
                    TitleBar {
                        id: titleBar

                        objectName: "titleBar"
                        anchors.left: parent.left
                        anchors.right: parent.right
                        visible: window.ownTitleBar
                        target: window
                        desktop: window.backend?.desktop ?? null
                    }
                }
                StatusStrip {
                    objectName: "statusStrip"
                    Layout.fillWidth: true
                    backend: window.backend
                }
            }
        }
        LaunchDock {
            id: dock

            objectName: "dock"
            Layout.fillWidth: true
            backend: window.backend
            side: window.side
            narrow: window.width < Style.px(820)
            sideWidth: sideBar.openWidth
            home: window.view === "home"
            onSideRequested: side => window.switchSide(side)
            fill: window.panelFill
            bottomLeftRadius: window.cornerRadius
            bottomRightRadius: window.cornerRadius
        }
    }
    WindowEdges {
        anchors.fill: parent
        radius: window.cornerRadius
        visible: window.ownTitleBar && window.visibility !== Window.Maximized
            && window.visibility !== Window.FullScreen
    }
}
