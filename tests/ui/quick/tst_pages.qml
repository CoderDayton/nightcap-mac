// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtTest
import Nightcap

TestCase {
    id: testCase

    name: "Pages"
    when: windowShown
    width: 200
    height: 100
    visible: true

    property Main window: null

    Component {
        id: mainComponent

        Main {
            backend: harness.backend
        }
    }

    function initTestCase() {
        window = mainComponent.createObject(testCase)
        verify(window !== null)
        harness.settle()
    }
    function cleanupTestCase() {
        window.destroy()
    }
    function pageIndex(id: string): int {
        for (let index = 0; index < harness.backend.pages.count; ++index) {
            if (harness.backend.pages.value(index, "pageId") === id)
                return index
        }
        return -1
    }
    function cleanup() {
        compare(harness.warnings.length, 0, harness.warnings.join("\n"))
    }

    Component {
        id: iconButton

        PushButton {
            glyph: "reset"
            tip: "Reset"
        }
    }

    // Switching between our title bar and the desktop's maps the window again; it must come back.
    function test_switching_the_title_bar_keeps_the_window_shown() {
        const setting = harness.item("launcher.system_title_bar")
        verify(setting !== null)
        for (const system of [true, false]) {
            verify(setting.set(system))
            tryCompare(window, "ownTitleBar", !system)
            wait(50)
            tryVerify(() => window.visible, 2000, "the window stayed hidden after the switch")
        }
    }

    function test_home_shows_the_chosen_app_icon() {
        window.show("home")
        harness.settle()
        const logo = findChild(window.contentItem, "logo")
        verify(logo !== null)
        compare(String(logo.source), harness.backend.appIcon.source)
    }

    Component {
        id: sideBarComponent

        SideBar {
            pages: harness.backend.pages
        }
    }

    // The whole brand row opens About, in the wide bar and the narrow one.
    function test_the_brand_row_opens_about_data() {
        return [{tag: "wide", compact: false, width: 260}, {tag: "narrow", compact: true, width: 64}]
    }
    function test_the_brand_row_opens_about(data) {
        const bar = createTemporaryObject(sideBarComponent, testCase,
                                          {width: data.width, height: 320, compact: data.compact, version: "9.8.7"})
        waitForRendering(bar)
        const brand = findChild(bar, "brand")
        verify(brand !== null)
        const spy = createTemporaryQmlObject("import QtTest; SignalSpy { signalName: \"aboutRequested\" }", testCase)
        spy.target = bar
        mouseClick(brand, brand.width / 2, brand.height / 2)
        compare(spy.count, 1)
        if (!data.compact)
            compare(findChild(bar, "brandVersion").text, "Mac edition · 9.8.7")
    }

    function test_the_entry_under_the_more_arrow_takes_clicks_data() {
        return [{tag: "beside the arrow", x: 30}, {tag: "on the arrow", x: -1}]
    }
    // The entry half-hidden under the "more below" arrow takes every click, the arrow's spot included.
    function test_the_entry_under_the_more_arrow_takes_clicks(data) {
        const bar = createTemporaryObject(sideBarComponent, testCase, {width: 260, height: 320})
        waitForRendering(bar)
        const list = findChild(bar, "pageList")
        const more = findChild(bar, "moreHint")
        const nav = findChild(bar, "navColumn")
        verify(list.interactive)
        tryVerify(() => more.visible)
        const x = data.x < 0 ? more.width / 2 : data.x
        const y = more.height - 8
        const entryAt = (item, point) => {
            for (const child of item.children) {
                if (!child.visible)
                    continue
                const local = child.mapFromItem(nav, point)
                if (child instanceof NavItem && child.contains(local))
                    return child
                const inner = entryAt(child, point)
                if (inner !== null)
                    return inner
            }
            return null
        }
        let entry = null
        for (let step = 0; step < 40 && entry === null; ++step) {
            entry = entryAt(nav, more.mapToItem(nav, x, y))
            if (entry === null)
                list.contentY += 2
        }
        verify(entry !== null, "no entry under the fade")
        verify(more.visible)
        const spy = createTemporaryQmlObject("import QtTest; SignalSpy { signalName: \"clicked\" }", testCase)
        spy.target = entry
        const before = list.contentY
        mouseClick(more, x, y)
        compare(spy.count, 1)
        compare(list.contentY, before)
    }

    function test_the_list_scrolls_to_the_page_that_opens() {
        const bar = createTemporaryObject(sideBarComponent, testCase, {width: 260, height: 320, view: ""})
        waitForRendering(bar)
        const list = findChild(bar, "pageList")
        compare(list.contentY, 0)
        bar.current = pageIndex("system")
        tryVerify(() => list.contentY > 0)
        bar.current = 0
        tryVerify(() => list.contentY < list.contentHeight - list.height)
    }

    // A click straight after a wheel scroll opens the entry under it.
    function test_an_entry_takes_a_click_right_after_a_wheel_scroll() {
        const bar = createTemporaryObject(sideBarComponent, testCase, {width: 260, height: 320})
        waitForRendering(bar)
        const list = findChild(bar, "pageList")
        verify(list.interactive)
        const spy = createTemporaryQmlObject("import QtTest; SignalSpy { signalName: \"picked\" }", testCase)
        spy.target = bar
        mouseWheel(list, list.width / 2, list.height / 2, 0, -240)
        tryVerify(() => list.contentY > 0)
        // The lowest entry in view, where the list just scrolled to.
        let spot = null
        const lowest = item => {
            for (const child of item.children) {
                if (child instanceof NavItem && child.visible) {
                    const centre = child.mapToItem(list, child.width / 2, child.height / 2)
                    if (centre.y > 0 && centre.y < list.height && (spot === null || centre.y > spot.y))
                        spot = centre
                }
                lowest(child)
            }
        }
        lowest(findChild(bar, "navColumn"))
        verify(spot !== null, "an entry is in view after the scroll")
        mouseClick(list, spot.x, spot.y)
        compare(spy.count, 1)
    }

    // Pointing at the list shows its scroll bar, before any scrolling.
    function test_pointing_at_the_list_shows_its_scroll_bar() {
        const height = window.height
        window.height = 420
        try {
            const bar = findChild(window.contentItem, "sideBar")
            const list = findChild(bar, "pageList")
            const scroller = findChild(bar, "pageScroller")
            tryVerify(() => list.interactive)
            mouseMove(bar, bar.width / 2, 4)
            tryVerify(() => !scroller.shown)
            mouseMove(list, list.width / 2, list.height / 2)
            tryVerify(() => scroller.shown)
            mouseMove(bar, bar.width / 2, 4)
            tryVerify(() => !scroller.shown)
        } finally {
            window.height = height
        }
    }

    function test_an_icon_only_button_centres_its_icon() {
        const button = createTemporaryObject(iconButton, testCase, {width: 40, height: 36})
        waitForRendering(button)
        const glyph = button.contentItem.children[0].children[0] ?? button.contentItem.children[0]
        const centre = glyph.mapToItem(button, glyph.width / 2, glyph.height / 2)
        fuzzyCompare(centre.x, button.width / 2, 0.5)
        fuzzyCompare(centre.y, button.height / 2, 0.5)
    }

    function test_every_page_loads_data() {
        const rows = []
        for (let index = 0; index < harness.backend.pages.count; ++index)
            rows.push({"tag": harness.backend.pages.value(index, "pageId"), "index": index})
        return rows
    }
    function test_every_page_loads(data) {
        verify(harness.backend.pages.count >= 6)
        window.goTo(data.index)
        compare(window.page, data.index)
        harness.settle()
        compare(window.view, "")
        compare(window.title, harness.backend.pages.value(data.index, "title") + " — Nightcap")
        compare(harness.unnamed(window.contentItem).join(", "), "")
        compare(rightAligned(window.contentItem).join(", "), "")
    }

    function named(item: Item, name: string): QtObject {
        for (const child of item.data) {
            if (child.objectName === name)
                return child
        }
        for (const child of item.children) {
            const found = named(child, name)
            if (found !== null)
                return found
        }
        return null
    }

    function rightAligned(item: Item): list<string> {
        let found = []
        if (item.visible && item instanceof TextInput && item.effectiveHorizontalAlignment !== TextInput.AlignLeft)
            found.push(item.text === "" ? String(item) : item.text)
        for (const child of item.children)
            found = found.concat(rightAligned(child))
        return found
    }

    function test_a_page_shows_its_content_again_after_leaving_it() {
        window.goTo(pageIndex("system"))
        harness.settle()
        const version = findChild(window.contentItem, "nightcapVersion")
        verify(version !== null)
        verify(version.visible)
        verify(version.height > 0)
        window.goTo(0)
        harness.settle()
        verify(!version.visible)
        window.goTo(pageIndex("system"))
        harness.settle()
        verify(version.visible)
        verify(version.height > 0)
    }

    function test_sheets_open_and_close_data() {
        return [
            {"tag": "about", "page": 0, "call": sheet => sheet.open()},
            {"tag": "nameSheet", "page": pageIndex("fflags"), "call": sheet => sheet.ask("new")},
            {"tag": "textSheet", "page": pageIndex("fflags"), "call": sheet => sheet.open()}
        ]
    }
    function test_sheets_open_and_close(data) {
        window.goTo(data.page)
        harness.settle()
        const sheet = findChild(window, data.tag) ?? named(window.contentItem, data.tag)
        verify(sheet !== null, data.tag)
        data.call(sheet)
        tryVerify(() => sheet.opened, 2000)
        compare(rightAligned(sheet.contentItem).join(", "), "")
        sheet.close()
        tryVerify(() => !sheet.visible, 2000)
    }

    function test_both_sizes_lay_out() {
        window.goTo(0)
        window.width = 640
        window.height = 560
        harness.settle()
        window.width = 1040
        window.height = 760
        harness.settle()
    }

    function boardOf(pageId: string, on = window): Item {
        on.goTo(pageIndex(pageId))
        harness.settle()
        let board = null
        tryVerify(() => {
            board = findChild(on.contentItem, "cardBoard_" + pageId)
            return board !== null && board.visible && board.width > 0
        }, 2000)
        return board
    }
    // Each card's place, with the section it belongs to.
    function placed(board: Item): var {
        const cards = []
        const headings = []
        let section = 0
        for (const child of board.children) {
            if (child.slot === undefined)
                continue
            if (child.heading !== "" && cards.length > 0)
                ++section
            const card = child.slot.mapToItem(board, 0, 0)
            cards.push({x: card.x, y: card.y, bottom: card.y + child.slot.height, section})
            if (child.heading !== "")
                headings.push({at: cards.length - 1, y: child.label.mapToItem(board, 0, 0).y})
        }
        return {cards, headings}
    }
    function columnCount(board: Item): int {
        return new Set(placed(board).cards.map(card => Math.round(card.x))).size
    }
    // True when no card is stretched past its own content to line up with the other column.
    function cardsKeepTheirHeight(board: Item): bool {
        for (const child of board.children) {
            if (child.slot !== undefined && Math.abs(child.slot.height - child.slot.implicitHeight) > 0.5)
                return false
        }
        return true
    }
    function resizeTo(width: int, height: int) {
        window.width = width
        window.height = height
        harness.settle()
    }
    function test_wide_windows_show_two_columns_of_cards_data() {
        return [{tag: "wide", width: 1600, columns: 2}, {tag: "narrow", width: 1040, columns: 1}]
    }
    function test_wide_windows_show_two_columns_of_cards(data) {
        try {
            resizeTo(data.width, 900)
            const board = boardOf("appearance")
            tryVerify(() => columnCount(board) === data.columns, 2000)
            verify(cardsKeepTheirHeight(board))
        } finally {
            resizeTo(1040, 760)
        }
    }
    function test_cards_keep_their_own_height_in_two_columns() {
        try {
            resizeTo(1600, 900)
            const board = boardOf("game")
            tryVerify(() => columnCount(board) === 2, 2000)
            verify(placed(board).headings.length > 1)
            tryVerify(() => cardsKeepTheirHeight(board), 2000)
        } finally {
            resizeTo(1040, 760)
        }
    }
    function test_a_heading_starts_below_every_card_before_it() {
        try {
            resizeTo(1600, 900)
            const board = boardOf("system")
            tryVerify(() => columnCount(board) === 2, 2000)
            tryVerify(() => {
                const layout = placed(board)
                if (layout.headings.length < 2)
                    return false
                return layout.headings.every(heading => layout.cards.slice(0, heading.at).every(card => card.bottom <= heading.y))
            }, 2000)
        } finally {
            resizeTo(1040, 760)
        }
    }
    function slotOf(board: Item, cardId: string): Item {
        for (const child of board.children) {
            if (child.slot !== undefined && child.slot.cardId === cardId)
                return child.slot
        }
        return null
    }
    function test_a_theme_tile_switches_the_theme() {
        const themes = harness.backend.theme
        const colors = harness.item("launcher.desktop_colors")
        boardOf("appearance")
        const tile = findChild(window.contentItem, "theme_nightcap")
        verify(tile !== null && !tile.pictured)
        verify(findChild(window.contentItem, "theme_desktop") === null)
        mouseClick(tile)
        tryCompare(themes, "current", "nightcap")
        colors.set(true)
        tryCompare(colors, "value", true)
        compare(themes.current, "nightcap")
        verify(tile.current)
        colors.set(false)
        harness.backend.config.clearStatus()
    }
    function test_an_accent_swatch_sets_the_accent_and_the_first_gives_the_themes_back() {
        const themes = harness.backend.theme
        boardOf("appearance")
        const teal = findChild(window.contentItem, "accent_teal")
        const own = findChild(window.contentItem, "accent_theme")
        verify(teal !== null && own !== null)
        verify(own.current)
        try {
            mouseClick(teal)
            tryCompare(themes, "accent", "#4b9b90")
            verify(teal.current && !own.current)
            mouseClick(own)
            tryCompare(themes, "accent", "")
            verify(own.current)

            // Custom opens the color dialog; its color becomes the accent and fills the swatch.
            const custom = findChild(window.contentItem, "accent_custom")
            const picker = findChild(window.contentItem, "accentPicker")
            mouseClick(custom)
            tryVerify(() => picker.item !== null && picker.item.visible, 3000)
            picker.item.selectedColor = "#123456"
            picker.item.accept()
            tryCompare(themes, "accent", "#123456")
            verify(custom.current && !own.current)
            tryVerify(() => custom.activeFocus, 3000)
            tryVerify(() => !picker.active, 3000)
        } finally {
            themes.chooseAccent("")
            harness.backend.config.clearStatus()
        }
    }
    // The Appearance theme card; its sheets live in the overlay, out of findChild's reach.
    function themeCard(): Item {
        boardOf("appearance")
        let item = findChild(window.contentItem, "themeSave")
        while (item !== null && item.nameDialog === undefined)
            item = item.parent
        verify(item !== null)
        return item
    }
    function test_a_changed_look_saves_as_a_theme_with_a_picture_of_the_launcher() {
        const themes = harness.backend.theme
        const sheet = themeCard().nameDialog
        const radius = harness.item("launcher.corner_radius")
        try {
            verify(radius.set(14))
            tryCompare(themes, "current", "")
            harness.settle()

            mouseClick(findChild(window.contentItem, "themeSave"))
            tryVerify(() => sheet.opened, 3000)
            const name = findChild(sheet.contentItem, "themeName")
            name.text = "Harbour"
            mouseClick(findChild(sheet.contentItem, "themeNameAccept"))
            tryCompare(themes, "current", "harbour")
            tryVerify(() => !sheet.visible, 2000)

            const tile = findChild(window.contentItem, "theme_harbour")
            verify(tile !== null)
            verify(tile.current && tile.pictured)

            // Switching away and back sets the theme's settings again.
            verify(themes.choose("nightcap"))
            tryCompare(radius, "value", 7)
            verify(themes.choose("harbour"))
            tryCompare(radius, "value", 14)
        } finally {
            themes.remove("harbour")
            radius.reset()
            harness.backend.config.clearStatus()
        }
    }
    function test_one_undo_takes_a_theme_back() {
        const themes = harness.backend.theme
        boardOf("appearance")
        try {
            verify(themes.chooseAccent("#123456"))
            verify(harness.item("launcher.corner_radius").set(12))
            tryCompare(themes, "current", "")
            mouseClick(findChild(window.contentItem, "theme_nightcap"))
            tryCompare(themes, "current", "nightcap")
            compare(themes.accent, "")
            compare(harness.item("launcher.corner_radius").value, 7)

            verify(harness.backend.config.undo())
            tryCompare(themes, "accent", "#123456")
            compare(harness.item("launcher.corner_radius").value, 12)
            compare(themes.current, "")
        } finally {
            themes.chooseAccent("")
            harness.item("launcher.corner_radius").reset()
            harness.backend.config.clearStatus()
        }
    }
    function test_a_saved_themes_menu_renames_and_asks_before_deleting() {
        const themes = harness.backend.theme
        const card = themeCard()
        const id = themes.saveAs("Tide pool", themes.captureWindow(window))
        verify(id !== "", themes.problem)
        try {
            let more = null
            tryVerify(() => (more = findChild(window.contentItem, "themeMenu_" + id)) !== null, 2000)
            const menu = more.resources.find(entry => entry.objectName === "themeMenuPopup")
            verify(menu !== undefined)
            mouseClick(more)
            tryVerify(() => menu.opened, 2000)
            menu.close()

            const sheet = card.nameDialog
            sheet.ask("rename", id, "Tide pool", undefined)
            tryVerify(() => sheet.opened, 2000)
            findChild(sheet.contentItem, "themeName").text = "Rock pool"
            mouseClick(findChild(sheet.contentItem, "themeNameAccept"))
            tryVerify(() => themes.themes.some(entry => entry.id === id && entry.name === "Rock pool"), 2000)

            const update = card.updateDialog
            tryVerify(() => !sheet.visible, 2000)
            more = findChild(window.contentItem, "themeMenu_" + id)
            more.shot = undefined
            mouseClick(more)
            verify(more.shot !== undefined)
            const reopened = more.resources.find(entry => entry.objectName === "themeMenuPopup")
            tryVerify(() => reopened.opened, 2000)
            reopened.close()
            verify(themes.chooseAccent("#123456"))
            update.themeId = id
            update.themeName = "Rock pool"
            update.shot = themes.captureWindow(window)
            update.open()
            tryVerify(() => update.opened, 2000)
            compare(themes.current, "")
            update.accepted()
            tryCompare(themes, "current", id)
            update.close()
            themes.chooseAccent("")

            const ask = card.deleteDialog
            ask.themeId = id
            ask.themeName = "Rock pool"
            ask.open()
            tryVerify(() => ask.opened, 2000)
            verify(themes.themes.some(entry => entry.id === id))
            ask.accepted()
            tryVerify(() => !themes.themes.some(entry => entry.id === id), 2000)
            compare(themes.current, "nightcap")
            ask.close()
        } finally {
            themes.remove(id)
            themes.dismissProblem()
            harness.backend.config.clearStatus()
        }
    }
    // The picture shows behind the pages, which turn see-through over it; it moves while the window is on screen, focused or not.
    function test_a_picture_background_shows_behind_the_pages() {
        const backdrop = findChild(window.contentItem, "backdrop")
        verify(backdrop !== null)
        verify(!backdrop.visible)
        const background = harness.backend.background
        const path = harness.picture()
        verify(path !== "")
        try {
            verify(harness.item("launcher.background_file").set(path))
            verify(harness.item("launcher.background").set("picture"))
            tryVerify(() => backdrop.visible, 3000)
            compare(background.problem, "")
            // Behind the whole window, the sidebar and dock tinting it rather than hiding it.
            compare(backdrop.width, window.width)
            compare(backdrop.height, window.height)
            const bar = findChild(window.contentItem, "sideBar")
            verify(bar.fill < 1)
            compare(background.playing, !harness.backend.restart.running)
            // At Fit, the window's own color fills around the picture, so full opacity stays solid.
            const base = findChild(window.contentItem, "windowBase")
            verify(!base.visible)
            verify(harness.item("launcher.background_fit").set("fit"))
            tryVerify(() => base.visible, 2000)
        } finally {
            harness.item("launcher.background_fit").set("fill")
            harness.item("launcher.background").set("none")
            harness.item("launcher.background_file").set("")
            tryVerify(() => !backdrop.visible, 3000)
            harness.backend.config.clearStatus()
        }
    }
    SignalSpy {
        id: reopenSpy

        target: harness.backend
        signalName: "reopenRequested"
    }
    // Text size scales what's in the window, not the window, which a tiling desktop may have sized itself.
    function test_text_size_leaves_the_window_size_alone() {
        const setting = harness.item("launcher.text_size")
        const fresh = createTemporaryObject(mainComponent, testCase)
        verify(fresh !== null)
        const width = fresh.width
        const height = fresh.height
        try {
            verify(setting.set(130))
            tryCompare(Style, "textSize", 1.3)
            compare(fresh.width, width)
            compare(fresh.height, height)
        } finally {
            setting.set(100)
            harness.backend.config.clearStatus()
        }
    }
    // Qt fixes the renderer per process, so a scene chosen on the CPU reopens the launcher on the GPU.
    function test_a_scene_on_the_cpu_reopens_the_launcher() {
        if (!harness.backend.scenes || testCase.GraphicsInfo.api !== GraphicsInfo.Software)
            skip("needs the scenes shader and the CPU renderer")
        reopenSpy.clear()
        try {
            verify(harness.item("launcher.renderer").set("cpu"))
            verify(harness.item("launcher.background").set("scene"))
            wait(50)
            compare(reopenSpy.count, 0)
            verify(harness.item("launcher.renderer").set("auto"))
            tryCompare(reopenSpy, "count", 1)
            verify(harness.item("launcher.background").set("none"))
            verify(harness.item("launcher.background").set("scene"))
            tryCompare(reopenSpy, "count", 2)
        } finally {
            harness.item("launcher.background").set("none")
            harness.item("launcher.renderer").set("auto")
            harness.backend.config.clearStatus()
        }
        wait(50)
        compare(reopenSpy.count, 2)
    }
    // Glass is the desktop blurring what shows through the window; where it can't, the switch would do nothing.
    function test_the_desktop_blur_switch_hides_where_the_desktop_cannot_blur() {
        boardOf("appearance")
        compare(harness.backend.desktopBlur, false)
        const corners = controlFor(window.contentItem, "launcher.corner_radius")
        verify(corners !== null && corners.visible)
        const blur = controlFor(window.contentItem, "launcher.blur_desktop")
        verify(blur === null || !blur.visible)
    }
    // Without a picture its rows would do nothing, so they're left out rather than greyed; choosing Picture shows them.
    function test_the_picture_rows_show_only_with_the_picture_background() {
        boardOf("appearance")
        const pictureOnly = ["launcher.background_file", "launcher.background_fit", "launcher.background_dim",
                             "launcher.background_blur"]
        const shown = key => {
            const control = controlFor(window.contentItem, key)
            return control !== null && control.visible
        }
        compare(harness.item("launcher.background").choice, "none")
        verify(shown("launcher.background"))
        for (const key of pictureOnly)
            verify(!shown(key), key)
        try {
            verify(harness.item("launcher.background").set("picture"))
            for (const key of pictureOnly)
                tryVerify(() => shown(key), 2000, key)
        } finally {
            harness.item("launcher.background").set("none")
            harness.backend.config.clearStatus()
        }
        for (const key of pictureOnly)
            tryVerify(() => !shown(key), 2000, key)
    }
    // Without blur the desktop behind gets in the way of the text below half, so the window stays at least half solid;
    // Glass blurs it, so Opacity reaches lower.
    function test_glass_lets_opacity_go_below_half() {
        boardOf("appearance")
        const bar = findChild(window.contentItem, "sideBar")
        const lowest = () => controlFor(window.contentItem, "launcher.window_opacity").item.minimum
        try {
            verify(harness.item("launcher.window_opacity").set(20))
            tryVerify(() => Math.abs(bar.fill - 0.5) < 0.01, 2000)
            compare(lowest(), 50)
            verify(harness.item("launcher.blur_desktop").set(true))
            harness.allowDesktopBlur(true)
            tryVerify(() => Math.abs(bar.fill - 0.2) < 0.01, 2000)
            compare(lowest(), 20)
            harness.allowDesktopBlur(false)
            tryVerify(() => Math.abs(bar.fill - 0.5) < 0.01, 2000)
        } finally {
            harness.allowDesktopBlur(false)
            harness.item("launcher.blur_desktop").set(false)
            harness.item("launcher.window_opacity").set(100)
            harness.backend.config.clearStatus()
        }
    }
    // The control a setting's row shows.
    function controlFor(item: Item, key: string): Item {
        if (item.setting !== undefined && item.setting !== null && item.setting.key === key && item.item !== undefined)
            return item
        for (const child of item.children) {
            const found = controlFor(child, key)
            if (found !== null)
                return found
        }
        return null
    }
    // The picture is one button the width of the card's other controls, named by its file.
    function test_the_picture_row_lines_up_with_the_cards_other_controls() {
        boardOf("appearance")
        const path = harness.picture()
        try {
            verify(harness.item("launcher.background_file").set(path))
            verify(harness.item("launcher.background").set("picture"))
            let button = null
            tryVerify(() => (button = findChild(window.contentItem, "pictureButton")) !== null && button.visible, 3000)
            const fit = controlFor(window.contentItem, "launcher.background_fit")
            verify(fit !== null)
            tryVerify(() => {
                const ours = button.parent.mapToItem(window.contentItem, 0, 0)
                const theirs = fit.mapToItem(window.contentItem, 0, 0)
                return Math.abs(ours.x - theirs.x) < 1 && Math.abs(button.parent.width - fit.width) < 1
            }, 2000)
            compare(button.text, path.split("/").pop())
        } finally {
            harness.item("launcher.background").set("none")
            harness.item("launcher.background_file").set("")
            harness.backend.config.clearStatus()
        }
    }
    function test_a_missing_picture_says_why_on_its_card() {
        boardOf("appearance")
        const note = findChild(window.contentItem, "backgroundProblem")
        verify(note !== null)
        try {
            verify(harness.item("launcher.background_file").set("/nonexistent/wallpaper.png"))
            verify(harness.item("launcher.background").set("picture"))
            tryVerify(() => note.visible, 3000)
            verify(note.text.indexOf("wallpaper.png") >= 0)
        } finally {
            harness.item("launcher.background").set("none")
            harness.item("launcher.background_file").set("")
            tryVerify(() => !note.visible, 3000)
            harness.backend.config.clearStatus()
        }
    }

    function rowNamed(item: Item, key: string): Item {
        for (const child of item.children) {
            const found = child.rowKey === key ? child : rowNamed(child, key)
            if (found !== null)
                return found
        }
        return null
    }
    function test_the_desktop_colors_switch_sits_in_the_theme_card() {
        const card = slotOf(boardOf("appearance"), "launcher_theme")
        verify(card !== null)
        const row = rowNamed(card, "launcher.desktop_colors")
        verify(row !== null && row.visible)
    }
    // A search hit on a page never opened before lands on its card in a wide window.
    function test_revealing_a_card_on_an_unopened_page_shows_it() {
        // Short enough that the page scrolls whatever the fonts.
        const fresh = createTemporaryObject(mainComponent, testCase, {width: 1600, height: 560})
        verify(fresh !== null)
        harness.settle()
        const index = pageIndex("discord")
        const cards = harness.backend.pages.value(index, "cards")
        const cardId = cards.value(cards.count - 1, "cardId")
        fresh.reveal(index, cardId, "")
        let slot = null
        let flick = null
        tryVerify(() => {
            const board = findChild(fresh.contentItem, "cardBoard_discord")
            if (board === null || board.width <= 0)
                return false
            for (const child of board.children) {
                if (child.slot !== undefined && child.cardId === cardId)
                    slot = child.slot
            }
            flick = board.parent.parent.parent
            if (slot === null || flick.contentY <= 0)
                return false
            const top = slot.mapToItem(flick, 0, 0).y
            return top >= 0 && top < flick.height
        }, 3000)
    }

    function test_clicking_off_a_text_field_takes_focus_from_it() {
        window.goTo(0)
        harness.settle()
        const field = firstInput(window.contentItem)
        verify(field !== null)
        mouseClick(field)
        verify(field.activeFocus)
        mouseClick(field)
        verify(field.activeFocus)
        mouseClick(window.contentItem, 4, window.contentItem.height - 4)
        verify(!field.activeFocus)
    }
    function firstInput(item: Item): Item {
        if (item.visible && item instanceof TextInput)
            return item
        for (const child of item.children) {
            const found = firstInput(child)
            if (found !== null)
                return found
        }
        return null
    }

    function test_search_finds_a_setting_and_shows_it() {
        const search = harness.backend.search
        search.query = "vsync"
        verify(search.results.count > 0)
        window.reveal(search.results.value(0, "page"), search.results.value(0, "card"), search.results.value(0, "key"))
        compare(window.page, search.results.value(0, "page"))
        search.query = ""
        harness.settle()
    }

    function test_the_launcher_opens_on_home_and_switches_views() {
        const home = findChild(window.contentItem, "home")
        verify(home !== null)
        window.show("home")
        harness.settle()
        verify(home.visible)
        compare(harness.unnamed(window.contentItem).join(", "), "")
        window.show("servers")
        harness.settle()
        const servers = findChild(window.contentItem, "servers")
        verify(servers !== null)
        verify(servers.visible)
        verify(!home.visible)
        compare(harness.unnamed(window.contentItem).join(", "), "")
        window.goTo(1)
        compare(window.view, "")
        compare(window.page, 1)
        harness.settle()
        verify(!servers.visible)
    }

    // --settings opens a settings page on the Studio side too.
    function test_settings_start_on_a_studio_page() {
        const side = window.side
        harness.backend.side = "studio"
        const fresh = createTemporaryObject(mainComponent, testCase, {startPage: "settings"})
        harness.settle()
        harness.backend.side = side
        compare(fresh.view, "")
        compare(harness.backend.pages.value(fresh.page, "pageId"), "graphics")
    }

    function test_studio_graphics_holds_only_what_studio_reads() {
        const side = window.side
        window.switchSide("studio")
        const board = boardOf("graphics")
        tryVerify(() => slotOf(board, "frame_rate") !== null && slotOf(board, "performance") !== null, 2000)
        for (const card of ["upscaling", "anti_aliasing", "bloom", "gpu"])
            tryVerify(() => slotOf(board, card) === null, 2000, card)
        compare(harness.unnamed(window.contentItem).join(", "), "")
        window.switchSide("player")
        tryVerify(() => slotOf(board, "upscaling") !== null && slotOf(board, "gpu") !== null, 2000)
        window.switchSide(side)
        harness.settle()
    }

    // Place files need Studio's app menu entry, so their switch brings a hidden one back.
    function test_links_and_files_have_their_own_switches() {
        window.revealCard("links")
        harness.settle()
        harness.backend.links.refresh()
        harness.backend.studioLinks.refresh()
        const roblox = findChild(window.contentItem, "openRobloxLinks")
        const studio = findChild(window.contentItem, "openStudioLinks")
        const files = findChild(window.contentItem, "openPlaceFiles")
        for (const toggle of [roblox, studio, files])
            verify(toggle !== null && toggle.visible && !toggle.on)
        studio.flipped(true)
        compare([roblox.on, studio.on, files.on].join(), "false,true,false")
        files.flipped(true)
        verify(harness.backend.studioMenu.shown)
        compare([roblox.on, studio.on, files.on].join(), "false,true,true")
        harness.backend.studioMenu.set(false)
        verify(!files.on)
        files.flipped(false)
        studio.flipped(false)
        compare([roblox.on, studio.on, files.on].join(), "false,false,false")
    }
    function test_the_sidebar_fits_at_the_first_size() {
        const side = window.side
        for (const shown of ["player", "studio"]) {
            window.switchSide(shown)
            harness.settle()
            const list = findChild(window.contentItem, "pageList")
            verify(list.contentHeight <= list.height, shown + ": " + list.contentHeight + " in " + list.height)
        }
        window.switchSide(side)
        harness.settle()
    }
    function test_studios_sidebar_names_each_section_once() {
        const side = window.side
        window.switchSide("studio")
        harness.settle()
        const bar = findChild(window.contentItem, "sideBar")
        const shown = window.studioPages.map(id => bar.studioHeading(pageIndex(id))).filter(name => name !== "")
        compare(shown.join(), "Roblox Studio,Online,Nightcap")
        window.switchSide(side)
        harness.settle()
    }

    function test_studio_has_an_app_menu_switch() {
        const side = window.side
        window.switchSide("studio")
        window.revealCard("links")
        harness.settle()
        const toggle = findChild(window.contentItem, "studioInAppMenu")
        verify(toggle !== null && toggle.visible)
        verify(!harness.backend.studioMenu.shown)
        toggle.flipped(true)
        verify(harness.backend.studioMenu.shown)
        compare(toggle.on, true)
        toggle.flipped(false)
        verify(!harness.backend.studioMenu.shown)
        window.switchSide(side)
        harness.settle()
    }

    function test_ai_tools_is_a_studio_page() {
        const side = window.side
        window.switchSide("studio")
        window.show("aitools")
        harness.settle()
        const page = findChild(window.contentItem, "aiToolsPage")
        verify(page !== null && page.visible)
        verify(findChild(window.contentItem, "aiToolsNav").visible)
        compare(harness.unnamed(window.contentItem).join(", "), "")
        const json = findChild(page, "mcpJson")
        mouseDrag(json, 1, 1, json.width - 2, json.height - 2)
        verify(json.selectedText.indexOf("robloxstudio") >= 0, "a drag selects the JSON")
        window.switchSide("player")
        compare(window.view, "home")
        verify(!findChild(window.contentItem, "aiToolsNav").visible)
        window.switchSide(side)
        harness.settle()
    }

    function test_experiences_lists_yours_and_your_groups_and_launches() {
        const side = window.side
        harness.recordLaunches(true)
        harness.offerStudio("current 0.751.0.1 0.751.0.1")
        window.switchSide("studio")
        window.show("experiences")
        harness.settle()
        const page = findChild(window.contentItem, "experiencesPage")
        verify(page !== null && page.visible)
        verify(findChild(window.contentItem, "experiencesNav").visible)
        const published = findChild(page, "publishedGrid")
        const files = findChild(page, "fileGrid")
        tryCompare(published.records, "count", 3)
        tryCompare(files.records, "count", 1)
        compare(harness.unnamed(window.contentItem).join(", "), "")

        const launch = findChild(published, "launchExperience")
        tryVerify(() => launch.enabled)
        mouseClick(launch)
        tryVerify(() => harness.launched() === "--studio --place-id 10 --universe-id 1", 5000, harness.launched())

        // A click on a card opens what is known about it; the public one has numbers.
        const sheet = findChild(page, "experienceSheet")
        sheet.show(page.experiences.details("2"))
        tryVerify(() => sheet.opened)
        compare(sheet.info.stats.length, 6)
        compare(harness.unnamed(window.contentItem).join(", "), "")
        sheet.close()
        tryVerify(() => !sheet.visible)
        mouseClick(findChild(published, "experienceName"))
        tryVerify(() => sheet.opened)
        compare(sheet.info.key, "1")
        compare(sheet.info.stats.length, 0)
        sheet.close()
        tryVerify(() => !sheet.visible)

        // Home lists the same file and published place under Jump back in, newest first.
        compare(page.experiences.recent.count, 2)
        window.show("home")
        const home = findChild(window.contentItem, "home")
        tryVerify(() => findChild(home, "studioJumpBack").visible)
        tryVerify(() => findChild(home, "recentExperience") !== null)
        compare(findChild(home, "recentExperience").name, "Obby prototype.rbxl")
        window.show("experiences")
        harness.settle()

        const owner = findChild(page, "experienceOwner")
        compare(owner.options.length, 3)
        compare(owner.current, "-1")
        owner.picked("7")
        tryCompare(published.records, "count", 1)
        compare(findChild(published, "experienceName").text, "Group Arena")

        // A running Studio takes a place file, not a published place.
        harness.openStudio()
        const file = findChild(files, "launchExperience")
        tryVerify(() => file.enabled, 8000)
        verify(!findChild(published, "launchExperience").enabled)
        verify(findChild(page, "closeStudioNote").visible)
        mouseClick(file)
        tryVerify(() => harness.launched().endsWith("Obby prototype.rbxl"), 5000, harness.launched())

        owner.picked("-1")
        harness.closeStudio()
        harness.removeStudio()
        harness.recordLaunches(false)
        window.switchSide("player")
        compare(window.view, "home")
        verify(!findChild(window.contentItem, "experiencesNav").visible)
        window.switchSide(side)
        harness.settle()
    }

    function test_servers_has_a_join_field() {
        window.show("servers")
        harness.settle()
        const field = findChild(window.contentItem, "joinGame")
        verify(field !== null, "the Servers page has the join field")
        compare(field.placeholderText, "Join a game by ID or roblox.com link")
        const button = findChild(window.contentItem, "joinGameButton")
        verify(button !== null, "the join field has a Join button")
        verify(!button.enabled, "nothing typed, nothing to join")
        field.text = "920587237"
        compare(button.enabled, field.enabled, "the button can join exactly when the field can")
        field.text = ""
    }

    // Two servers of one game differ by where they are.
    function test_home_rows_show_the_server_city() {
        window.show("home")
        harness.settle()
        const home = findChild(window.contentItem, "home")
        tryVerify(() => harness.backend.servers.recent.count > 0, 5000)
        const details = findChild(home, "serverDetails")
        verify(details !== null)
        verify(details.text.indexOf("City 15") >= 0, details.text)
    }

    // Opens a server's menu, checks the entry's words and clicks it.
    function chooseForServer(servers, name, text) {
        const button = findChild(servers, "serverMore")
        verify(button !== null && button.visible, "a server has a menu")
        const menu = button.resources.find(entry => entry.objectName === "serverMenu")
        mouseClick(button)
        tryVerify(() => menu.opened)
        const entry = findChild(menu.contentItem, name)
        verify(entry !== null && entry.visible, name)
        compare(entry.text, text)
        mouseClick(entry)
    }

    function test_servers_copies_a_link_to_the_server() {
        window.show("servers")
        harness.settle()
        const servers = findChild(window.contentItem, "servers")
        tryCompare(harness.backend.servers.list, "count", 15, 5000)
        chooseForServer(servers, "copyServerLink", "Copy server link")
        compare(harness.backend.status, "Copied the server link")
        const field = findChild(servers, "joinGame")
        field.text = ""
        field.paste()
        compare(field.text, "https://coderdayton.github.io/nightcap/join.html#placeId=15&gameInstanceId=0000-15")
        field.text = ""
    }

    function test_servers_adds_and_removes_a_game_shortcut() {
        window.show("servers")
        harness.settle()
        const servers = findChild(window.contentItem, "servers")
        tryCompare(harness.backend.servers.list, "count", 15, 5000)
        const place = harness.backend.servers.list.value(0, "placeId")
        const shortcuts = harness.backend.shortcuts
        const menu = findChild(servers, "serverMore").resources.find(entry => entry.objectName === "serverMenu")
        const choose = (name, text) => {
            chooseForServer(servers, name, text)
            tryVerify(() => !menu.visible)
        }
        choose("desktopShortcut", "Add to desktop")
        verify(shortcuts.onDesktop(place))
        verify(!shortcuts.inAppMenu(place))
        choose("appMenuShortcut", "Add to app menu")
        verify(shortcuts.inAppMenu(place))
        choose("desktopShortcut", "Remove from desktop")
        verify(!shortcuts.onDesktop(place))
        choose("appMenuShortcut", "Remove from app menu")
        verify(!shortcuts.inAppMenu(place))
    }

    function test_servers_pages_through_the_history() {
        window.show("servers")
        harness.settle()
        const servers = findChild(window.contentItem, "servers")
        tryCompare(harness.backend.servers.list, "count", 15, 5000)
        const pager = findChild(servers, "serverPager")
        const range = findChild(pager, "serverRange")
        const previous = findChild(pager, "previousServers")
        const next = findChild(pager, "nextServers")
        // The pager sits under the rows, so it is scrolled to first, as a user would.
        const press = button => {
            servers.contentY = Math.max(0, servers.contentHeight - servers.height)
            wait(50)
            mouseClick(button)
        }
        verify(pager.visible)
        compare(range.text, "1–10 of 15")
        verify(!previous.enabled)
        press(next)
        compare(range.text, "11–15 of 15")
        compare(servers.contentY, 0, "a new page starts at the top")
        verify(!next.enabled)
        press(previous)
        compare(range.text, "1–10 of 15")
    }

    function test_an_update_floats_over_home_and_moves_nothing() {
        window.show("home")
        harness.settle()
        const banner = findChild(window.contentItem, "updateBanner")
        verify(banner !== null)
        verify(!banner.visible)
        const logo = findChild(window.contentItem, "logo")
        // A status an earlier test cleared may still be folding away, and its last sliver moves Home.
        const strip = findChild(window.contentItem, "statusStrip")
        tryVerify(() => strip.height === 0, 2000)
        const before = logo.mapToItem(window.contentItem, 0, 0)
        harness.offerNightcap("9.9.9", true)
        tryVerify(() => banner.visible, 5000)
        compare(findChild(banner, "bannerHeadline").text, "Nightcap 9.9.9 is out")
        compare(findChild(banner, "bannerButton").text, "Update")
        compare(findChild(banner, "bannerButton").primary, false, "Play is the only accent button")
        wait(50)
        compare(logo.mapToItem(window.contentItem, 0, 0).y, before.y)
        harness.offerNightcap("9.9.9", false)
        tryVerify(() => !banner.visible, 5000)
    }

    // Every page but Home starts below the banner, and the dock leaves Nightcap's updates to it.
    function test_the_banner_is_on_every_page_and_the_only_place() {
        const banner = findChild(window.contentItem, "updateBanner")
        const dock = findChild(window.contentItem, "dock")
        const side = window.side
        window.show("servers")
        harness.settle()
        const servers = findChild(window.contentItem, "servers")
        const top = () => servers.mapToItem(window.contentItem, 0, 0).y
        const before = top()
        const line = dock.line(dock.view)
        harness.offerNightcap("9.9.9", true)
        tryVerify(() => banner.visible, 5000)
        compare(findChild(banner, "bannerHeadline").text, "Nightcap 9.9.9 is out")
        tryVerify(() => top() === before + banner.height, 2000)
        compare(dock.line(dock.view), line, "the dock says nothing of it")
        window.goTo(0)
        verify(banner.visible)
        window.switchSide("studio")
        window.show("home")
        verify(banner.visible)
        compare(findChild(banner, "bannerHeadline").text, "Nightcap 9.9.9 is out")
        window.switchSide(side)
        window.show("servers")
        harness.offerNightcap("9.9.9", false)
        tryVerify(() => !banner.visible, 5000)
        tryVerify(() => top() === before, 2000)
        window.show("home")
    }

    function test_a_failed_check_is_not_a_failed_update() {
        window.show("home")
        harness.offerNightcap("9.9.9", true)
        const banner = findChild(window.contentItem, "updateBanner")
        tryVerify(() => banner.visible, 5000)
        harness.failNightcapCheck()
        const nightcap = window.backend.nightcapUpdates
        tryVerify(() => !nightcap.checking && nightcap.error !== "", 5000)
        compare(findChild(banner, "bannerDetail").text, "You have " + nightcap.version)
        nightcap.dismiss()
        harness.offerNightcap("9.9.9", false)
        tryVerify(() => !banner.visible, 5000)
    }

    function test_the_dock_holds_play_and_the_skip_toggle() {
        const dock = findChild(window.contentItem, "dock")
        verify(dock !== null)
        for (const name of ["play", "skipLauncher", "dockHeadline"])
            verify(findChild(dock, name) !== null, name)
        verify(findChild(window.contentItem, "sideBar") !== null)
        verify(findChild(findChild(window.contentItem, "sideBar"), "play") === null, "Play moved out of the sidebar")
    }

    // The status's second line is the same with the pointer on it or away; ready puts both versions there.
    function test_the_switch_status_fits_beside_the_drawing() {
        const dock = findChild(window.contentItem, "dock")
        const headline = findChild(dock, "dockHeadline")
        const side = window.side
        const width = window.width
        window.width = 1100
        window.switchSide("studio")
        harness.openStudio()
        try {
            tryCompare(headline, "text", "Running · Studio 0.751", 5000)
            compare(dock.sideWidth, Style.px(248))
            // The room it gets, as whether the words fit depends on the system's font.
            tryVerify(() => headline.width >= Style.px(127))
        } finally {
            harness.closeStudio()
            window.switchSide(side)
            window.width = width
        }
    }

    function test_the_switch_shows_each_app_its_own_drawing() {
        const dock = findChild(window.contentItem, "dock")
        const button = findChild(dock, "dockArt")
        compare(button.side, window.side)
        tryCompare(button, "status", Image.Ready)
        const menu = findChild(dock, "appMenu")
        menu.open()
        try {
            tryVerify(() => menu.opened)
            for (const app of ["player", "studio"]) {
                const row = findChild(menu.contentItem, app === "player" ? "pickPlayer" : "pickStudio")
                verify(row !== null, app)
                const art = findChild(row, "pickArt")
                tryCompare(art, "status", Image.Ready)
                verify(String(art.source).endsWith(app === "player" ? "/logo.svg" : "/selected.svg"), art.source)
            }
        } finally {
            menu.close()
            tryVerify(() => !menu.visible)
        }
    }

    function test_the_status_line_does_not_change_on_hover() {
        const dock = findChild(window.contentItem, "dock")
        const status = findChild(dock, "appSwitch")
        const detail = findChild(dock, "dockHeadline")
        verify(detail !== null)
        mouseMove(window.contentItem, 0, 0)
        const away = detail.text
        mouseMove(status, status.width / 2, status.height / 2)
        wait(100)
        compare(detail.text, away)
        compare(dock.showVersions, undefined, "no hover-only versions")
        mouseMove(window.contentItem, 0, 0)
    }

    function test_the_dock_shows_studio_running_until_it_closes() {
        const side = window.side
        const dock = findChild(window.contentItem, "dock")
        const headline = findChild(dock, "dockHeadline")
        const launch = findChild(dock, "launchStudio")
        window.switchSide("studio")
        harness.openStudio()
        try {
            tryCompare(headline, "text", "Running · Studio 0.751", 5000)
            verify(!launch.enabled, "a second Studio would quit at once")
            harness.closeStudio()
            // Nothing tells the launcher, so it has to notice by itself.
            tryCompare(headline, "text", "Ready · Studio 0.751", 5000)
            verify(launch.enabled)
        } finally {
            harness.closeStudio()
            harness.removeStudio()
            window.switchSide(side)
        }
        tryVerify(() => harness.backend.studio.installed === "", 5000)
    }

    function test_a_newer_studio_shows_in_the_dock_and_on_its_home() {
        const side = window.side
        const dock = findChild(window.contentItem, "dock")
        const headline = findChild(dock, "dockHeadline")
        const banner = findChild(window.contentItem, "updateBanner")
        window.switchSide("studio")
        window.show("home")
        harness.offerStudio("available 0.751.0.1 0.751.0.2")
        try {
            tryCompare(headline, "text", "New Studio is out · 0.751.0.2, you have 0.751.0.1", 5000)
            verify(findChild(dock, "downloadNow").visible)
            verify(findChild(dock, "launchStudio").enabled, "the installed one still starts")
            compare(findChild(banner, "bannerHeadline").text, "Roblox Studio 0.751.0.2 is out")
            window.switchSide("player")
            verify(findChild(banner, "bannerHeadline").text.indexOf("Studio") < 0)
        } finally {
            harness.offerStudio("current 0.751.0.2 0.751.0.2")
            tryCompare(harness.backend.studio.updates, "newer", "", 5000)
            harness.removeStudio()
            window.switchSide(side)
        }
        tryVerify(() => harness.backend.studio.installed === "", 5000)
    }

    function test_a_damaged_studio_offers_its_download() {
        const side = window.side
        const dock = findChild(window.contentItem, "dock")
        window.switchSide("studio")
        harness.offerStudio("missing - 0.751.0.1")
        try {
            tryCompare(findChild(dock, "dockHeadline"), "text", "Studio's files are damaged · Download it again", 5000)
            verify(findChild(dock, "downloadNow").visible)
        } finally {
            harness.offerStudio("current 0.751.0.1 0.751.0.1")
            tryCompare(harness.backend.studio.updates, "required", false, 5000)
            harness.removeStudio()
            window.switchSide(side)
        }
        tryVerify(() => harness.backend.studio.installed === "", 5000)
    }

    // Closing the launcher ends the updater it started.
    function test_closing_asks_while_studio_installs() {
        const fresh = createTemporaryObject(mainComponent, testCase)
        harness.settle()
        harness.installStudio()
        verify(harness.backend.studio.updates.downloading)
        try {
            verify(!fresh.canReopen)
            fresh.close()
            verify(fresh.visible)
            const ask = findChild(fresh, "updatingGuard")
            verify(ask !== null)
            tryVerify(() => ask.visible, 2000)
            verify(ask.text.indexOf("Roblox Studio") >= 0, ask.text)
            ask.close()
        } finally {
            harness.finishStudio()
        }
        tryVerify(() => !harness.backend.studio.updates.downloading, 5000)
    }

    function test_unsaved_flags_hold_the_page() {
        const fflags = harness.backend.fflags
        let flagsPage = -1
        for (let index = 0; index < harness.backend.pages.count; ++index) {
            if (harness.backend.pages.value(index, "kind") === "flags")
                flagsPage = index
        }
        window.goTo(flagsPage)
        harness.settle()
        verify(fflags.setOn(fflags.flags.value(0, "key"), !fflags.flags.value(0, "on")))
        verify(fflags.dirty)
        window.goTo(0)
        compare(window.page, flagsPage)
        window.show("home")
        compare(window.view, "")
        const side = window.side
        window.switchSide("studio")
        compare(window.side, side)
        compare(window.page, flagsPage)
        fflags.discard()
        verify(!fflags.dirty)
        window.goTo(0)
        compare(window.page, 0)
    }
}
