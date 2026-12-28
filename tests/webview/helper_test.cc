// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <functional>
#include <string>

#include "instance/fixtures.h"
#include "nightcap/webview/host.h"
#include "nightcap/webview/panel_display.h"
#include "nightcap/webview/panel_keys.h"

namespace nightcap::webview {
namespace {

using Clock = std::chrono::steady_clock;
using instance::testing::ScopedVariable;

int closed_local_port() {
    const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size = sizeof address;
    ::bind(fd, reinterpret_cast<sockaddr*>(&address), sizeof address);
    ::getsockname(fd, reinterpret_cast<sockaddr*>(&address), &size);
    ::close(fd);
    return ntohs(address.sin_port);
}

class WebViewHelperTest : public ::testing::Test {
protected:
    void SetUp() override {
        const char* gate = std::getenv("NIGHTCAP_WEBVIEW_TEST");
        if (gate == nullptr || std::string(gate) != "1")
            GTEST_SKIP() << "set NIGHTCAP_WEBVIEW_TEST=1 to run the real helper";
        if (std::getenv("DISPLAY") == nullptr && std::getenv("WAYLAND_DISPLAY") == nullptr)
            GTEST_SKIP() << "no display";
        if (std::getenv("XDG_DATA_HOME") == nullptr || std::getenv("XDG_CACHE_HOME") == nullptr) {
            GTEST_SKIP() << "set throwaway XDG_DATA_HOME and XDG_CACHE_HOME";
        }
    }

    bool wait_for(Helper& helper, const std::function<bool(const Event&)>& wanted,
                  std::chrono::seconds limit = std::chrono::seconds(30)) {
        const auto deadline = Clock::now() + limit;
        while (Clock::now() < deadline && helper.running()) {
            pollfd entry{helper.wake_fd(), POLLIN, 0};
            ::poll(&entry, 1, 200);
            for (Event& event : helper.drain()) {
                const bool match = wanted(event);
                events_.push_back(std::move(event));
                if (match) return true;
            }
        }
        return false;
    }

    std::vector<Event> events_;
};

KeyLevels us_letters(std::uint32_t mac_key) {
    constexpr std::pair<std::uint32_t, char> kLetters[] = {{0, 'a'}, {8, 'c'}, {9, 'v'}, {6, 'z'}, {14, 'e'}};
    if (mac_key == 24) return {kDeadKey | 0xfe51, 0, 0, 0};
    if (mac_key == 61) return {kComposeKey, 0, 0, 0};
    for (const auto& [key, letter] : kLetters) {
        if (key == mac_key) return {static_cast<std::uint32_t>(letter), static_cast<std::uint32_t>(letter - 32), 0, 0};
    }
    return {};
}

TEST_F(WebViewHelperTest, TheRealHelperLoadsLocalContentSyncsTheSignInAndClosesCleanly) {
    const ScopedVariable host("NIGHTCAP_HTTP_PROXY_HOST", "127.0.0.1");
    const ScopedVariable port("NIGHTCAP_HTTP_PROXY_PORT", std::to_string(closed_local_port()));
    const ScopedVariable scheme("NIGHTCAP_HTTP_PROXY_SCHEME", "http");
    const ScopedVariable helper_path("NIGHTCAP_WEBVIEW_HELPER", std::string(NIGHTCAP_WEBVIEW_HELPER_BINARY));
    auto launched =
        launch(NIGHTCAP_WEBVIEW_HELPER_BINARY, {"https://www.roblox.com/nightcap-helper-test", SignIn::kRetain});
    ASSERT_TRUE(launched) << launched.error().message;
    Helper& helper = **launched;
    ASSERT_TRUE(wait_for(helper, [](const Event& e) { return e.kind == EventKind::kReady; })) << "the window came up";
    ASSERT_TRUE(wait_for(helper, [](const Event& e) {
        return e.kind == EventKind::kNavigationState && e.state.stage == NavigationStage::kFailedProvisional;
    })) << "the first load ran once and failed at the closed local proxy";
    ASSERT_TRUE(wait_for(helper, [](const Event& e) {
        return e.kind == EventKind::kNavigationState && e.state.stage == NavigationStage::kFinished;
    })) << "the error page is shown";

    ASSERT_TRUE(helper.send(Control::evaluate("location.href = 'about:blank';")));
    ASSERT_TRUE(wait_for(helper, [](const Event& e) {
        return e.kind == EventKind::kNavigationState && e.state.stage == NavigationStage::kFinished &&
               e.state.url == "about:blank";
    })) << "local content loads";

    ASSERT_TRUE(helper.send(Control::sign_in_set("NIGHTCAPTESTTOKEN")));
    ASSERT_TRUE(wait_for(helper, [](const Event& e) {
        return e.kind == EventKind::kSignIn && e.text == "NIGHTCAPTESTTOKEN";
    })) << "the installed sign-in is captured back";
    ASSERT_TRUE(helper.send(Control::of(ControlOp::kSignInClear)));
    ASSERT_TRUE(wait_for(helper, [](const Event& e) { return e.kind == EventKind::kSignedOut; }))
        << "the clear is reported once";

    const Clock::time_point before = Clock::now();
    ASSERT_TRUE(helper.send(Control::of(ControlOp::kClose)));
    EXPECT_FALSE(wait_for(helper, [](const Event&) { return false; }, std::chrono::seconds(10)));
    EXPECT_FALSE(helper.running());
    EXPECT_LT(Clock::now() - before, std::chrono::milliseconds(1900)) << "the helper left on its own, not by SIGTERM";
    std::size_t signed_out = 0;
    for (const Event& event : events_) signed_out += event.kind == EventKind::kSignedOut;
    EXPECT_EQ(signed_out, 1u);
}

TEST_F(WebViewHelperTest, APageInAPanelPaintsAndTakesInput) {
    const ScopedVariable host("NIGHTCAP_HTTP_PROXY_HOST", "127.0.0.1");
    const ScopedVariable port("NIGHTCAP_HTTP_PROXY_PORT", std::to_string(closed_local_port()));
    const ScopedVariable scheme("NIGHTCAP_HTTP_PROXY_SCHEME", "http");
    const ScopedVariable helper_path("NIGHTCAP_WEBVIEW_HELPER", std::string(NIGHTCAP_WEBVIEW_HELPER_BINARY));
    std::string clipboard = "pasted";
    std::uint32_t cursor = 0;
    PanelSize size{400, 300, 1.25};
    auto opened = PanelDisplay::open(size, panel_keymap(us_letters),
                                     {.changed = {},
                                      .cursor = [&](std::uint32_t shape) { cursor = shape; },
                                      .clipboard = [&] { return clipboard; },
                                      .copied = [&](std::string text) { clipboard = std::move(text); },
                                      .copied_image = {}});
    ASSERT_TRUE(opened);
    PanelDisplay& display = **opened;
    display.set_visible(true);
    display.set_focused(true);
    Start start{.url = "https://www.roblox.com/nightcap-helper-test"};
    start.panel = true;
    auto launched = launch(NIGHTCAP_WEBVIEW_HELPER_BINARY, start, display.take_client());
    ASSERT_TRUE(launched) << launched.error().message;
    Helper& helper = **launched;

    const auto pump = [&](const std::function<bool()>& done, int seconds = 20) {
        const auto deadline = Clock::now() + std::chrono::seconds(seconds);
        while (Clock::now() < deadline && helper.running() && display.alive()) {
            if (done()) return true;
            pollfd entries[] = {{helper.wake_fd(), POLLIN, 0}, {display.wake_fd(), POLLIN, 0}};
            ::poll(entries, 2, 100);
            for (Event& event : helper.drain()) events_.push_back(std::move(event));
            display.dispatch();
        }
        return done();
    };
    const auto pixel = [&](int x, int y) {
        const int width = static_cast<int>(size.width * size.scale),
                  height = static_cast<int>(size.height * size.scale);
        std::vector<std::uint32_t> pixels(static_cast<std::size_t>(width * height), 0);
        display.draw({pixels.data(), width, height, 0, 0}, {0, 0, width, height});
        return pixels[static_cast<std::size_t>(y * width + x)];
    };
    const auto finished = [&](const std::string& url) {
        return [&, url] {
            return std::ranges::any_of(events_, [&](const Event& e) {
                return e.kind == EventKind::kNavigationState && e.state.stage == NavigationStage::kFinished &&
                       (url.empty() || e.state.url == url);
            });
        };
    };
    ASSERT_TRUE(pump(finished(""), 30));
    ASSERT_TRUE(helper.send(Control::evaluate("location.href = 'about:blank';")));
    ASSERT_TRUE(pump(finished("about:blank")));
    ASSERT_TRUE(helper.send(Control::evaluate(R"(
        const s = document.documentElement.style;
        document.body.innerHTML = '<textarea id=t style="position:fixed;left:50px;top:50px;width:200px;height:100px">';
        s.background = '#ff0000';
        document.onmousedown = e => { if (e.clientX == 300 && e.clientY == 200) s.background = '#00ff00'; };
        document.onwheel = e => { if (e.deltaY > 0) s.background = '#0000ff'; };
        t.onfocus = () => { s.background = '#ff00ff'; };
        t.oninput = () => {
            if (t.value == 'aApasted') s.background = '#ffff00';
            if (t.value == '\u00e9') s.background = '#010203';
            if (t.value == '\u00e8') s.background = '#040506';
            if (t.value == 'q') s.background = '#070809';
            if (t.value == '\u304b\u306a') s.background = '#0a0b0c';
            if (t.value == '\u4eee\u540d') s.background = '#0d0e0f';
        };
        window.onresize = () => { if (innerWidth == 480 && innerHeight == 320) s.background = '#00ffff'; };
        0;
    )")));
    EXPECT_TRUE(pump([&] { return pixel(5, 5) == 0xffff0000; })) << std::hex << pixel(5, 5);
    EXPECT_TRUE(pump([&] { return pixel(499, 374) == 0xffff0000; })) << "no frame, and the page reaches the last pixel";

    display.motion(100, 100);
    EXPECT_TRUE(pump([&] { return cursor == 9; })) << "the text pointer, not " << cursor;
    display.motion(300, 200);
    display.button(0x110, true);
    display.button(0x110, false);
    EXPECT_TRUE(pump([&] { return pixel(5, 5) == 0xff00ff00; })) << std::hex << pixel(5, 5);
    display.scroll(0, 1, false);
    EXPECT_TRUE(pump([&] { return pixel(5, 5) == 0xff0000ff; })) << std::hex << pixel(5, 5);

    display.motion(100, 100);
    display.button(0x110, true);
    display.button(0x110, false);
    EXPECT_TRUE(pump([&] { return pixel(5, 5) == 0xffff00ff; })) << std::hex << pixel(5, 5);
    const auto press = [&](std::uint32_t mac_key, std::uint32_t modifiers) {
        display.modifiers(modifiers, 0);
        display.key(*linux_key(mac_key), true);
        display.key(*linux_key(mac_key), false);
        display.modifiers(0, 0);
    };
    press(0, 0);
    press(0, kPanelShift);
    press(9, kPanelControl);
    EXPECT_TRUE(pump([&] { return pixel(5, 5) == 0xffffff00; })) << std::hex << pixel(5, 5);
    press(0, kPanelControl);
    press(8, kPanelControl);
    EXPECT_TRUE(pump([&] { return clipboard == "aApasted"; })) << clipboard;
    press(24, 0);
    press(14, 0);
    EXPECT_TRUE(pump([&] { return pixel(5, 5) == 0xff010203; }))
        << "a dead accent and a letter type one character: " << std::hex << pixel(5, 5);
    press(0, kPanelControl);
    press(61, 0);
    press(50, 0);
    press(14, 0);
    EXPECT_TRUE(pump([&] { return pixel(5, 5) == 0xff040506; }))
        << "Compose, a grave and a letter type one character: " << std::hex << pixel(5, 5);
    press(0, kPanelControl);
    display.set_keymap(
        panel_keymap([](std::uint32_t key) { return key == 0 ? KeyLevels{'q', 'Q', 0, 0} : us_letters(key); }));
    press(0, 0);
    EXPECT_TRUE(pump([&] { return pixel(5, 5) == 0xff070809; }))
        << "an open page types in the new layout: " << std::hex << pixel(5, 5);
    display.set_keymap(panel_keymap(us_letters));

    ASSERT_TRUE(pump([&] { return display.caret().has_value(); })) << "the page asks for an input method";
    EXPECT_TRUE(display.caret()->x0 >= 50 && display.caret()->x1 <= 250) << display.caret()->x0;
    EXPECT_TRUE(display.caret()->y0 >= 50 && display.caret()->y1 <= 150) << display.caret()->y0;
    ASSERT_TRUE(helper.send(Control::evaluate("t.select(); s.background = '#101112'; 0;")));
    ASSERT_TRUE(pump([&] { return pixel(5, 5) == 0xff101112; }));
    display.compose("\u304b\u306a", 6, 6);
    EXPECT_TRUE(pump([&] { return pixel(5, 5) == 0xff0a0b0c; }))
        << "unfinished text shows in the page: " << std::hex << pixel(5, 5);
    display.insert("\u4eee\u540d");
    EXPECT_TRUE(pump([&] { return pixel(5, 5) == 0xff0d0e0f; }))
        << "and the settled text takes its place: " << std::hex << pixel(5, 5);
    ASSERT_TRUE(helper.send(Control::evaluate("t.blur(); 0;")));
    EXPECT_TRUE(pump([&] { return !display.caret(); })) << "nothing takes text";
    ASSERT_TRUE(helper.send(Control::evaluate("t.focus(); 0;")));
    EXPECT_TRUE(pump([&] { return display.caret().has_value(); }));
    ASSERT_TRUE(helper.send(Control::evaluate(
        "document.body.insertAdjacentHTML('beforeend', '<input type=password id=p>'); p.focus(); 0;")));
    EXPECT_TRUE(pump([&] { return !display.caret(); })) << "an input method never sees a password";
    ASSERT_TRUE(helper.send(Control::evaluate("p.remove(); t.focus(); 0;")));

    clipboard = "copied elsewhere";
    display.set_focused(false);
    ASSERT_TRUE(helper.send(
        Control::evaluate("t.select(); s.background = document.execCommand('copy') ? '#123456' : '#654321'; 0;")));
    EXPECT_TRUE(pump([&] { return pixel(5, 5) == 0xff123456; })) << "the page did try: " << std::hex << pixel(5, 5);
    EXPECT_FALSE(pump([&] { return clipboard != "copied elsewhere"; }, 1)) << clipboard;
    display.set_focused(true);

    size = {480, 320, 1};
    display.resize(size);
    EXPECT_TRUE(pump([&] { return pixel(5, 5) == 0xff00ffff; })) << std::hex << pixel(5, 5);
    EXPECT_EQ(pixel(479, 319), 0xff00ffff);

    // Out of sight it paints nothing.
    display.set_visible(false);
    pump([] { return false; }, 1);
    (void)display.take_damage();
    ASSERT_TRUE(helper.send(Control::evaluate(
        "setInterval(() => document.documentElement.style.background = Math.random() < .5 ? 'red' : 'blue', 16);")));
    pump([] { return false; }, 1);
    EXPECT_TRUE(display.take_damage().empty());
    display.set_visible(true);
    EXPECT_TRUE(pump([&] { return !display.take_damage().empty(); }));

    helper.send(Control::of(ControlOp::kClose));
    pump([] { return false; }, 10);
    EXPECT_FALSE(helper.running());
}

TEST_F(WebViewHelperTest, OnlyStudiosPagesAskAboutAMessageToStudio) {
    const ScopedVariable host("NIGHTCAP_HTTP_PROXY_HOST", "127.0.0.1");
    const ScopedVariable port("NIGHTCAP_HTTP_PROXY_PORT", std::to_string(closed_local_port()));
    const ScopedVariable scheme("NIGHTCAP_HTTP_PROXY_SCHEME", "http");
    const ScopedVariable helper_path("NIGHTCAP_WEBVIEW_HELPER", std::string(NIGHTCAP_WEBVIEW_HELPER_BINARY));
    for (const bool studio : {true, false}) {
        SCOPED_TRACE(studio ? "Studio" : "Player");
        events_.clear();
        Start start{.url = "https://www.roblox.com/nightcap-helper-test", .host_decides_navigation = true};
        start.panel = studio;
        auto launched = launch(NIGHTCAP_WEBVIEW_HELPER_BINARY, start);
        ASSERT_TRUE(launched) << launched.error().message;
        Helper& helper = **launched;
        ASSERT_TRUE(wait_for(helper, [](const Event& e) {
            return e.kind == EventKind::kNavigationState && e.state.stage == NavigationStage::kFinished;
        }));

        const std::string message = "https://studiomsgbus.rbx.com/message?msg0=hello";
        ASSERT_TRUE(helper.send(Control::evaluate("location.href = '" + message + "';")));
        const bool asked = wait_for(
            helper, [](const Event& e) { return e.kind == EventKind::kNavigationRequest; },
            std::chrono::seconds(studio ? 10 : 2));
        EXPECT_EQ(asked, studio);
        if (asked) {
            EXPECT_EQ(events_.back().request.url, message);
            ASSERT_TRUE(helper.send(Control::decide(events_.back().request.id, false)));
            EXPECT_FALSE(wait_for(
                helper, [](const Event& e) { return e.kind == EventKind::kNavigationState; }, std::chrono::seconds(2)))
                << "a refused message leaves the page as it is";
        }
        helper.send(Control::of(ControlOp::kClose));
        wait_for(helper, [](const Event&) { return false; }, std::chrono::seconds(10));
    }
}

}
}
