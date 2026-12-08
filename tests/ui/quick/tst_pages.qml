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
        window.goTo(pageIndex("visuals"))
        harness.settle()
        const skies = findChild(window.contentItem, "skies")
        verify(skies !== null)
        verify(skies.visible)
        verify(skies.height > 40)
        window.goTo(0)
        harness.settle()
        verify(!skies.visible)
        window.goTo(pageIndex("visuals"))
        harness.settle()
        verify(skies.visible)
        verify(skies.height > 40)
    }

    function test_sheets_open_and_close_data() {
        return [
            {"tag": "about", "page": 0, "call": sheet => sheet.open()},
            {"tag": "nameSheet", "page": pageIndex("fflags"), "call": sheet => sheet.ask("new")},
            {"tag": "textSheet", "page": pageIndex("fflags"), "call": sheet => sheet.open()},
            {"tag": "skyNameSheet", "page": pageIndex("visuals"), "call": sheet => sheet.ask("Roblox")}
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

    function test_sky_tiles_keep_one_size_however_many_there_are() {
        window.goTo(pageIndex("visuals"))
        harness.settle()
        const skies = findChild(window.contentItem, "skies")
        const tiles = skies.children.filter(item => item.visible && item.width > 0)
        verify(tiles.length >= 1)
        for (const tile of tiles)
            compare(tile.width, tiles[0].width)
        verify(tiles[0].width <= skies.parent.width / 4, "a lone tile does not stretch across the card")
        for (let i = 1; i < tiles.length && tiles[i].y === tiles[0].y; ++i)
            compare(tiles[i].x, tiles[i - 1].x + tiles[i - 1].width + skies.columnSpacing, "tiles pack to the left")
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
        const before = logo.mapToItem(window.contentItem, 0, 0)
        harness.offerNightcap("9.9.9", true)
        tryVerify(() => banner.visible, 5000)
        compare(findChild(banner, "bannerHeadline").text, "Nightcap 9.9.9 is out")
        compare(findChild(banner, "bannerButton").text, "Update")
        compare(findChild(banner, "bannerButton").primary, false, "Play is the only accent button")
        wait(50)
        compare(logo.mapToItem(window.contentItem, 0, 0).y, before.y)
        window.show("servers")
        verify(!banner.visible)
        window.show("home")
        harness.offerNightcap("9.9.9", false)
        tryVerify(() => !banner.visible, 5000)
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
        verify(findChild(window.contentItem, "dockDetail").text !== "Nightcap update failed")
        nightcap.dismiss()
        harness.offerNightcap("9.9.9", false)
        tryVerify(() => !banner.visible, 5000)
    }

    function test_the_banner_waits_for_nightcaps_answer() {
        window.show("home")
        harness.offerNightcap("", false)
        tryVerify(() => !window.backend.nightcapUpdates.checking, 5000)
        harness.offerRoblox("required 0.748.0.1 0.750.0.1 rejected")
        const banner = findChild(window.contentItem, "updateBanner")
        tryVerify(() => window.backend.updates.needsNightcap && !window.backend.updates.notInstalled, 5000)
        verify(!banner.visible)
        tryCompare(findChild(window.contentItem, "dockHeadline"), "text", "Roblox 0.750.0.1 needs a Nightcap update", 5000)
        harness.offerRoblox("")
        tryVerify(() => window.backend.updates.notInstalled, 5000)
    }

    function test_a_rejected_roblox_leaves_the_banner_to_nightcap() {
        window.show("home")
        harness.offerNightcap("9.9.9", true)
        harness.offerRoblox("available 0.748.0.1 0.750.0.1 rejected")
        const banner = findChild(window.contentItem, "updateBanner")
        tryVerify(() => window.backend.updates.newer !== "" && !window.backend.updates.notInstalled, 5000)
        tryCompare(findChild(banner, "bannerHeadline"), "text", "Nightcap 9.9.9 is out", 5000)
        tryCompare(findChild(window.contentItem, "dockHeadline"), "text", "Nightcap 9.9.9 is out", 5000)
        // Roblox still joins games, so the failed test launch is told once, not as an error.
        const notice = findChild(window, "rejectedNotice")
        tryVerify(() => notice.opened, 5000)
        compare(notice.heading, "Roblox 0.750.0.1 can't run yet")
        notice.close()
        tryVerify(() => !notice.visible && window.backend.updates.rejectionNotice === "", 5000)
        compare(notice.heading, "Roblox 0.750.0.1 can't run yet", "the text holds while it fades")
        harness.offerRoblox("")
        tryVerify(() => window.backend.updates.notInstalled, 5000)
        harness.offerNightcap("9.9.9", false)
        tryVerify(() => !banner.visible, 5000)
    }

    function test_a_rejected_roblox_leaves_home_once_its_notice_is_read() {
        window.show("home")
        harness.offerNightcap("", false)
        tryVerify(() => !window.backend.nightcapUpdates.checking, 5000)
        harness.offerRoblox("available 0.748.0.1 0.751.0.1 rejected")
        const banner = findChild(window.contentItem, "updateBanner")
        const notice = findChild(window, "rejectedNotice")
        tryVerify(() => notice.opened, 5000)
        tryCompare(findChild(banner, "bannerHeadline"), "text", "Roblox 0.751.0.1 is out", 5000)
        notice.close()
        tryVerify(() => !banner.visible, 5000)
        tryCompare(findChild(window.contentItem, "dockHeadline"), "text", "Ready to play", 5000)
        harness.offerRoblox("")
        tryVerify(() => window.backend.updates.notInstalled, 5000)
    }

    function test_the_dock_holds_play_and_the_skip_toggle() {
        const dock = findChild(window.contentItem, "dock")
        verify(dock !== null)
        for (const name of ["play", "playVr", "skipLauncher", "dockHeadline"])
            verify(findChild(dock, name) !== null, name)
        verify(findChild(window.contentItem, "sideBar") !== null)
        verify(findChild(findChild(window.contentItem, "sideBar"), "play") === null, "Play moved out of the sidebar")
    }

    // The status's second line is the same with the pointer on it or away; ready puts both versions there.
    function test_the_status_line_does_not_change_on_hover() {
        const dock = findChild(window.contentItem, "dock")
        const status = findChild(dock, "dockStatus")
        const detail = findChild(dock, "dockDetail")
        verify(detail !== null)
        mouseMove(window.contentItem, 0, 0)
        const away = detail.text
        mouseMove(status, status.width / 2, status.height / 2)
        wait(100)
        compare(detail.text, away)
        compare(dock.showVersions, undefined, "no hover-only versions")
        mouseMove(window.contentItem, 0, 0)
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
        fflags.discard()
        verify(!fflags.dirty)
        window.goTo(0)
        compare(window.page, 0)
    }
}
