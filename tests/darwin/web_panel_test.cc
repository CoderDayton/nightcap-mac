// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>
#include <linux/input-event-codes.h>

#include <chrono>
#include <memory>
#include <optional>
#include <thread>

#include "darwin/appkit/ak.h"
#include "darwin/foundation/fnd.h"
#include "darwin/webkit/webkit.h"
#include "nightcap/darwin/appkit.h"
#include "nightcap/darwin/coregraphics.h"
#include "nightcap/darwin/dispatch.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/webview/panel_keys.h"
#include "test_backends.h"
#include "webview/panel_client.h"

namespace nightcap::darwin {
void ensure_foundation_defined();
namespace {

using fnd::msg;
using objc::Id;

constexpr std::uint32_t kRed = 0xffff0000u, kGreen = 0xff00ff00u, kBlue = 0xff0000ffu;

struct Opened {
    std::optional<webview::Start> start;
    UniqueFd display;
    bool closed = false;
};

class QuietPage final : public webkit::Page {
public:
    explicit QuietPage(std::shared_ptr<Opened> opened) : opened_(std::move(opened)) {}
    ~QuietPage() override { opened_->closed = true; }
    bool running() const override { return true; }
    int wake_fd() const override { return -1; }
    bool send(const webview::Control&) override { return true; }
    std::vector<webview::Event> drain() override { return {}; }
    void close() override {}

private:
    std::shared_ptr<Opened> opened_;
};

// A page in a 400x300 window, 50 points from its left and 160 from its top.
class DarwinWebPanel : public ::testing::Test, protected webview::PanelClient {
protected:
    void SetUp() override {
        testing::TestBackends::Use("headless", [] { return std::make_unique<appkit::HeadlessBackend>(); });
        attach_thread();
        ensure_foundation_defined();
        make_appkit();
        app_ = msg(cls("NSApplication"), "sharedApplication");
        webkit::set_opener([opened = opened_](webview::Start start, UniqueFd display) {
            opened->start = std::move(start);
            opened->display = std::move(display);
            return Result<std::unique_ptr<webkit::Page>>(std::make_unique<QuietPage>(opened));
        });
        static const objc::Class qt_window = fnd::Builder("QNSWindow", objc::class_named("NSWindow")).finish();
        window_ = msg<Id, ak::Rect, std::uint64_t, std::uint64_t, signed char>(
            msg(fnd::as_id(qt_window), "alloc"),
            "initWithContentRect:styleMask:backing:defer:", ak::rect_of(0, 0, 400, 300), 1, 2, 0);
        msg<void>(window_, "setContentView:",
                  msg<Id, ak::Rect>(msg(cls("NSView"), "alloc"), "initWithFrame:", ak::rect_of(0, 0, 400, 300)));
        msg<void>(window_, "makeKeyAndOrderFront:", nullptr);
        view_ = msg<Id, ak::Rect>(msg(cls("WKWebView"), "alloc"), "initWithFrame:", ak::rect_of(50, 40, 200, 100));
        msg<void>(msg(window_, "contentView"), "addSubview:", view_);
    }
    void TearDown() override {
        if (view_ != nullptr) drop_view();
        msg<void>(window_, "close");
        use_host_displays(false);
    }

    void open_page() {
        use_host_displays(true);
        load();
        ASSERT_TRUE(opened_->start);
        ASSERT_TRUE(opened_->start->panel);
        connect(std::move(opened_->display));
        page_ = window();
        PanelClient::paint(page_.surface, 200, 100, kRed);
        exchange();
    }
    void load() {
        msg(view_, "loadRequest:",
            msg(cls("NSURLRequest"), "requestWithURL:",
                msg(cls("NSURL"), "URLWithString:", fnd::string_utf8("https://create.roblox.com/store/models"))));
    }
    void drop_view() {
        msg<void>(view_, "removeFromSuperview");
        objc::release(std::exchange(view_, nullptr));
    }

    void serve() override {
        pump();
        webkit::pump();
        pump();
    }
    void pump() {
        Id past = msg(cls("NSDate"), "distantPast");
        while (Id event = msg<Id, std::uint64_t, Id, Id, signed char>(
                   app_, "nextEventMatchingMask:untilDate:inMode:dequeue:", ~std::uint64_t{0}, past, nullptr, 1))
            msg<void>(app_, "sendEvent:", event);
    }
    void mouse(appkit::EventKind kind, double x, double y, double wheel = 0) {
        appkit::RawEvent event;
        event.kind = kind, event.x = x, event.y = y, event.dy = wheel;
        inject(std::move(event));
    }
    void inject(appkit::RawEvent event) {
        event.window = ak::S(window_).backend_id;
        static_cast<appkit::HeadlessBackend&>(appkit_backend()).inject(std::move(event));
    }
    std::uint32_t pixel(int x, int y) {
        Id content = msg(window_, "contentView");
        msg<void>(content, "lockFocus");
        const std::optional<ak::FocusTarget> target = ak::focus_target();
        const std::uint32_t found = target ? target->pixels[y * target->width + x] : 1;
        msg<void>(content, "unlockFocus");
        return found;
    }

    static Id cls(const char* name) { return fnd::as_id(objc::class_named(name)); }

    std::shared_ptr<Opened> opened_ = std::make_shared<Opened>();
    Id app_ = nullptr, window_ = nullptr, view_ = nullptr;
    Window page_{};
};

// First here: the event methods stay once a panel has opened.
TEST_F(DarwinWebPanel, ThePlayersWebViewsStayAsTheyWere) {
    load();
    ASSERT_TRUE(opened_->start);
    EXPECT_FALSE(opened_->start->panel);
    EXPECT_TRUE(opened_->start->hidden);
    EXPECT_LT(opened_->display.get(), 0);
    for (const char* name : {"mouseDown:", "keyDown:", "scrollWheel:", "acceptsFirstResponder"}) {
        EXPECT_EQ(objc::find_imp(objc::class_named("WKWebView"), objc::sel_register(name)),
                  objc::find_imp(objc::class_named("NSView"), objc::sel_register(name)))
            << name;
    }
}

TEST_F(DarwinWebPanel, ThePageShowsInItsPanelOverWhatQtDraws) {
    open_page();
    EXPECT_FALSE(opened_->start->hidden);
    EXPECT_EQ(pixel(50, 160), kRed);
    EXPECT_EQ(pixel(249, 259), kRed);
    EXPECT_NE(pixel(49, 160), kRed);
    EXPECT_NE(pixel(250, 259), kRed);

    Id content = msg(window_, "contentView");
    msg<void>(content, "lockFocus");
    const std::optional<ak::FocusTarget> target = ak::focus_target();
    ASSERT_TRUE(target);
    std::fill_n(target->pixels, target->width * target->height, kBlue);
    target->damage->Add({0, 0, target->width, target->height});
    msg<void>(content, "unlockFocus");
    msg<void>(window_, "flushWindow");
    pump();
    EXPECT_EQ(pixel(50, 160), kRed);
    EXPECT_EQ(pixel(49, 160), kBlue);
}

TEST_F(DarwinWebPanel, ThePageFollowsItsViewsSizeAndHidesWithIt) {
    open_page();
    msg<void, ak::Size>(view_, "setFrameSize:", {120, 80});
    auto events = exchange();
    ASSERT_NE(find(events, page_.role, 0), nullptr);
    EXPECT_EQ(words(*find(events, page_.role, 0)).at(0), 120u);
    EXPECT_EQ(words(*find(events, page_.role, 0)).at(1), 80u);
    acknowledge(events, page_.xdg);

    msg<void, signed char>(view_, "setHidden:", 1);
    exchange();
    EXPECT_NE(pixel(60, 200), kRed);
    const std::uint32_t callback = take();
    send(page_.surface, 3).u32(callback);
    send(page_.surface, 6);
    EXPECT_EQ(find(exchange(), callback, 0), nullptr);
    msg<void, signed char>(view_, "setHidden:", 0);
    EXPECT_NE(find(exchange(), callback, 0), nullptr);
}

TEST_F(DarwinWebPanel, ClicksWheelAndKeysReachThePage) {
    using enum appkit::EventKind;
    open_page();
    mouse(kMouseMoved, 60, 175);
    auto events = exchange();
    ASSERT_NE(find(events, pointer_, 0), nullptr);
    EXPECT_EQ(words(*find(events, pointer_, 0)).at(2), 10u * 256);
    EXPECT_EQ(words(*find(events, pointer_, 0)).at(3), 15u * 256);

    mouse(kMouseDown, 60, 175);
    mouse(kMouseUp, 60, 175);
    events = exchange();
    ASSERT_NE(find(events, pointer_, 3), nullptr);
    EXPECT_EQ(words(*find(events, pointer_, 3)).at(2), std::uint32_t{BTN_LEFT});
    EXPECT_NE(find(events, keyboard_, 1), nullptr) << "a click gives the page the keys";

    // The desktop's Ctrl arrives as Command.
    appkit::RawEvent key;
    key.kind = kKeyDown, key.key = 0, key.modifiers = 1u << 20;
    key.text = key.unmodified_text = "a";
    inject(key);
    events = exchange();
    ASSERT_NE(find(events, keyboard_, 3), nullptr);
    EXPECT_EQ(words(*find(events, keyboard_, 3)).at(2), std::uint32_t{KEY_A});
    ASSERT_NE(find(events, keyboard_, 4), nullptr);
    EXPECT_EQ(words(*find(events, keyboard_, 4)).at(1), webview::kPanelControl);

    mouse(kScroll, 60, 175, -1);
    events = exchange();
    ASSERT_NE(find(events, pointer_, 9), nullptr);
    EXPECT_EQ(words(*find(events, pointer_, 9)), (std::vector<std::uint32_t>{0, 120}));

    mouse(kMouseMoved, 10, 10);
    EXPECT_NE(find(exchange(), pointer_, 1), nullptr);
    msg<signed char>(window_, "makeFirstResponder:", nullptr);
    EXPECT_NE(find(exchange(), keyboard_, 2), nullptr);
}

TEST_F(DarwinWebPanel, AnInputMethodTypesIntoThePage) {
    using enum appkit::EventKind;
    open_page();
    const std::uint32_t field = take();
    send(bind("zwp_text_input_manager_v3"), 1).u32(field).u32(seat_);
    mouse(kMouseDown, 60, 175);
    mouse(kMouseUp, 60, 175);
    ASSERT_NE(find(exchange(), field, 0), nullptr);
    const auto& backend = static_cast<appkit::HeadlessBackend&>(appkit_backend());
    const auto takes_text = [&](bool wanted) {
        for (int i = 0; i < 50 && backend.text_input().active != wanted; ++i) {
            exchange();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return backend.text_input().active;
    };
    EXPECT_FALSE(takes_text(false));
    send(field, 1);
    send(field, 6).i32(10).i32(20).i32(1).i32(16);
    send(field, 7);
    ASSERT_TRUE(takes_text(true));
    EXPECT_EQ(backend.text_input().caret.x, 60);
    EXPECT_EQ(backend.text_input().caret.y, 180);
    EXPECT_EQ(backend.text_input().caret.height, 16);

    appkit::RawEvent typed;
    typed.kind = kTextEditing, typed.text = "\u304b\u306a", typed.selection_start = 1;
    inject(typed);
    auto events = exchange();
    ASSERT_NE(find(events, field, 2), nullptr);
    EXPECT_EQ(words(*find(events, field, 2)).at(3), 3u) << "the cursor in bytes";
    typed = {};
    typed.kind = kTextInput, typed.text = "\u4eee";
    inject(typed);
    EXPECT_NE(find(exchange(), field, 3), nullptr);

    send(field, 2);
    send(field, 7);
    EXPECT_FALSE(takes_text(false));
}

TEST_F(DarwinWebPanel, AModifierHeldSinceBeforeThePageHadTheKeysIsNotPressedByItsRelease) {
    using enum appkit::EventKind;
    open_page();
    mouse(kMouseDown, 60, 175);
    mouse(kMouseUp, 60, 175);
    exchange();
    const auto shift = [&](bool down) {
        appkit::RawEvent event;
        event.kind = kFlagsChanged, event.key = 56, event.modifiers = down ? 1u << 17 : 0;
        inject(event);
        const auto events = exchange();
        const auto* key = find(events, keyboard_, 3);
        return key != nullptr ? static_cast<int>(words(*key).at(3)) : -1;
    };
    EXPECT_EQ(shift(false), -1);
    EXPECT_EQ(shift(true), 1);
    EXPECT_EQ(shift(false), 0);
}

TEST_F(DarwinWebPanel, APageGetsRightCtrlAndRightAltAsCtrlAndAlt) {
    using enum appkit::EventKind;
    open_page();
    mouse(kMouseDown, 60, 175);
    mouse(kMouseUp, 60, 175);
    exchange();
    const auto held = [&](std::uint32_t mac_key, std::uint32_t flags) {
        appkit::RawEvent event;
        event.kind = kFlagsChanged, event.key = mac_key, event.modifiers = flags;
        inject(event);
        const auto events = exchange();
        EXPECT_NE(find(events, keyboard_, 3), nullptr);
        const auto* modifiers = find(events, keyboard_, 4);
        return modifiers != nullptr ? words(*modifiers).at(1) : ~0u;
    };
    EXPECT_EQ(held(54, 0x42100), webview::kPanelControl);
    EXPECT_EQ(held(54, 0x100), 0U);
    EXPECT_EQ(held(61, 0x80140), webview::kPanelAlt);
    EXPECT_EQ(held(61, 0x100), 0U);
}

TEST_F(DarwinWebPanel, AnOpenPageFollowsTheKeyboardLayout) {
    using enum appkit::EventKind;
    auto& backend = static_cast<appkit::HeadlessBackend&>(appkit_backend());
    open_page();
    mouse(kMouseDown, 60, 175);
    mouse(kMouseUp, 60, 175);
    exchange();
    const auto right_alt = [&] {
        appkit::RawEvent event;
        event.kind = kFlagsChanged, event.key = 61;
        inject(event);
        const auto events = exchange();
        const auto* key = find(events, keyboard_, 3);
        return key != nullptr ? static_cast<int>(words(*key).at(3)) : -1;
    };
    const auto change_layout = [&] {
        appkit::RawEvent event;
        event.kind = kKeyboardLayout;
        inject(event);
        return find(exchange(), keyboard_, 0) != nullptr;
    };
    EXPECT_EQ(right_alt(), -1);
    EXPECT_FALSE(change_layout()) << "nothing changed";

    // Compose on Right Alt holds no modifier.
    backend.dead[KEY_RIGHTALT] = {0xff20, 0xff20, 0xff20, 0xff20};
    EXPECT_TRUE(change_layout());
    EXPECT_EQ(right_alt(), 1);
    EXPECT_EQ(right_alt(), 0);
    backend.dead.clear();
    backend.typed[0] = {'q', 'Q', 0, 0};
    EXPECT_TRUE(change_layout());
    EXPECT_EQ(right_alt(), -1);
    backend.typed.clear();
}

TEST_F(DarwinWebPanel, APageRepaintWakesTheApp) {
    open_page();
    PanelClient::paint(page_.surface, 200, 100, kGreen);
    ASSERT_TRUE(wire_->Flush());
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (pixel(50, 160) != kGreen && std::chrono::steady_clock::now() < deadline) {
        drain_main_queue(std::chrono::milliseconds(20));
        pump();
    }
    EXPECT_EQ(pixel(50, 160), kGreen);
}

TEST_F(DarwinWebPanel, AClosedPanelTakesItsPageAlong) {
    open_page();
    drop_view();
    pump();
    EXPECT_TRUE(opened_->closed);
    EXPECT_NE(pixel(50, 160), kRed);
}

}  // namespace
}  // namespace nightcap::darwin
