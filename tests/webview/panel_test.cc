// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <fcntl.h>
#include <gtest/gtest.h>
#include <poll.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <string>
#include <vector>

#include "nightcap/webview/panel_display.h"
#include "nightcap/webview/panel_keys.h"
#include "panel/surface.h"
#include "webview/panel_client.h"

namespace nightcap::webview {
namespace {

using graphics::Box;
using panel::Request;

constexpr std::uint32_t kRed = 0xffff0000, kGreen = 0xff00ff00, kHalfBlue = 0x80000080;

class PanelTest : public ::testing::Test, protected PanelClient {
protected:
    void SetUp() override { open({200, 100, 1}); }

    void open(PanelSize size) {
        PanelDisplay::Host host;
        host.changed = [this] { ++changes_; };
        host.cursor = [this](std::uint32_t shape) { cursor_ = shape; };
        host.clipboard = [this] { return clipboard_; };
        host.copied = [this](std::string text) { clipboard_ = std::move(text); };
        host.copied_image = [this](std::string png) { image_ = std::move(png); };
        auto opened = PanelDisplay::open(size, "keymap", std::move(host));
        ASSERT_TRUE(opened);
        display_ = std::move(*opened);
        connect(display_->take_client());
    }
    void serve() override { display_->dispatch(); }

    std::vector<std::uint32_t> picture(int width = 200, int height = 100) {
        std::vector<std::uint32_t> pixels(static_cast<std::size_t>(width * height), 0);
        display_->draw({pixels.data(), width, height, 0, 0}, {0, 0, width, height});
        return pixels;
    }

    std::unique_ptr<PanelDisplay> display_;
    int changes_ = 0;
    std::uint32_t cursor_ = 99;
    std::string clipboard_, image_;
};

TEST_F(PanelTest, PageWindowFillsThePanelAndDrawsIntoIt) {
    const Window w = window();
    const Request* size = find(configured_, w.role, 0);
    ASSERT_NE(size, nullptr);
    EXPECT_EQ(words(*size).at(0), 200u);
    EXPECT_EQ(words(*size).at(1), 100u);
    paint(w.surface, 200, 100, kRed);
    exchange();
    EXPECT_EQ(changes_, 1);
    EXPECT_FALSE(display_->take_damage().empty());
    const auto pixels = picture();
    EXPECT_EQ(pixels.front(), kRed);
    EXPECT_EQ(pixels.back(), kRed);
}

TEST_F(PanelTest, DrawsOnlyTheAskedBoxAtItsPlace) {
    const Window w = window();
    paint(w.surface, 200, 100, kRed);
    exchange();
    std::vector<std::uint32_t> pixels(300 * 120, 7);
    display_->draw({pixels.data(), 300, 120, 50, 10}, {0, 0, 20, 5});
    EXPECT_EQ(pixels[10 * 300 + 50], kRed);
    EXPECT_EQ(pixels[14 * 300 + 69], kRed);
    EXPECT_EQ(pixels[10 * 300 + 49], 7u);
    EXPECT_EQ(pixels[10 * 300 + 70], 7u);
    EXPECT_EQ(pixels[15 * 300 + 50], 7u);
}

TEST_F(PanelTest, DamageIsWhatThePageRepainted) {
    const Window w = window();
    paint(w.surface, 200, 100, kRed);
    exchange();
    (void)display_->take_damage();
    const std::uint32_t painted = buffer(200, 100, kGreen);
    send(w.surface, 1).u32(painted).i32(0).i32(0);
    send(w.surface, 9).i32(10).i32(20).i32(30).i32(40);
    send(w.surface, 6);
    exchange();
    const graphics::Damage damage = display_->take_damage();
    ASSERT_EQ(damage.boxes().size(), 1u);
    EXPECT_EQ(damage.boxes().front(), (Box{10, 20, 40, 60}));
    const auto pixels = picture();
    EXPECT_EQ(pixels[20 * 200 + 10], kGreen);
    EXPECT_EQ(pixels[0], kRed);
}

TEST_F(PanelTest, BuffersComeBackAtOnce) {
    const Window w = window();
    const std::uint32_t painted = buffer(200, 100, kRed);
    send(w.surface, 1).u32(painted).i32(0).i32(0);
    send(w.surface, 6);
    EXPECT_NE(find(exchange(), painted, 0), nullptr);
}

TEST_F(PanelTest, OnlyAVisiblePageGetsFrames) {
    const Window w = window();
    paint(w.surface, 200, 100, kRed);
    const std::uint32_t callback = take();
    send(w.surface, 3).u32(callback);
    send(w.surface, 6);
    EXPECT_EQ(find(exchange(), callback, 0), nullptr);
    display_->set_visible(true);
    EXPECT_NE(find(exchange(), callback, 0), nullptr);

    const std::uint32_t second = take();
    send(w.surface, 3).u32(second);
    send(w.surface, 6);
    EXPECT_EQ(find(exchange(), second, 0), nullptr);
    pollfd wake{display_->wake_fd(), POLLIN, 0};
    ASSERT_EQ(::poll(&wake, 1, 1000), 1);
    EXPECT_NE(find(exchange(), second, 0), nullptr);
}

TEST_F(PanelTest, APageStillPaintingGetsOnlyTheNewestSize) {
    const Window w = window();
    exchange();
    display_->resize({210, 100, 1});
    display_->resize({220, 100, 1});
    display_->resize({230, 100, 1});
    const auto first = exchange();
    EXPECT_EQ(std::ranges::count_if(first, [&](const Request& e) { return e.object == w.role && e.opcode == 0; }), 1);
    EXPECT_EQ(words(*find(first, w.role, 0)).at(0), 210u);
    acknowledge(first, w.xdg);
    const auto second = exchange();
    ASSERT_NE(find(second, w.role, 0), nullptr);
    EXPECT_EQ(words(*find(second, w.role, 0)).at(0), 230u);
}

TEST_F(PanelTest, PopupStaysInsideThePanelAndBlends) {
    const Window w = window();
    paint(w.surface, 200, 100, kRed);
    exchange();
    const Window menu = popup(w, {150, 80, 170, 90}, 60, 40);
    const auto place = words(*find(configured_, menu.role, 0));
    // There is no room to the right or below, so its place is further left and above its anchor.
    EXPECT_EQ(place, (std::vector<std::uint32_t>{140, 40, 60, 40}));
    paint(menu.surface, 60, 40, kHalfBlue);
    exchange();
    const auto pixels = picture();
    EXPECT_EQ(pixels[40 * 200 + 140], 0xff7f0080u);
    EXPECT_EQ(pixels[39 * 200 + 140], kRed);

    display_->set_visible(true);
    display_->set_focused(true);
    exchange();
    display_->set_focused(false);
    EXPECT_NE(find(exchange(), menu.role, 1), nullptr);
}

TEST_F(PanelTest, PointerGoesToWhatIsUnderIt) {
    const Window w = window();
    paint(w.surface, 200, 100, kRed);
    exchange();
    const Window menu = popup(w, {0, 0, 10, 10}, 50, 50);
    paint(menu.surface, 50, 50, kGreen);
    exchange();
    display_->motion(100, 60);
    auto events = exchange();
    ASSERT_NE(find(events, pointer_, 0), nullptr);
    EXPECT_EQ(words(*find(events, pointer_, 0)).at(1), w.surface);
    display_->button(0x110, true);
    // Held, it stays with the page.
    display_->motion(5, 15);
    events = exchange();
    EXPECT_EQ(find(events, pointer_, 1), nullptr);
    ASSERT_NE(find(events, pointer_, 2), nullptr);
    display_->button(0x110, false);
    events = exchange();
    ASSERT_NE(find(events, pointer_, 0), nullptr);
    const auto entered = words(*find(events, pointer_, 0));
    EXPECT_EQ(entered.at(1), menu.surface);
    EXPECT_EQ(entered.at(2), 5u * 256);
    EXPECT_EQ(entered.at(3), 5u * 256);
}

TEST_F(PanelTest, WheelAndTouchpadScroll) {
    const Window w = window();
    paint(w.surface, 200, 100, kRed);
    display_->motion(1, 1);
    exchange();
    display_->motion(2, 2);
    display_->scroll(0, 1, false);
    auto events = exchange();
    EXPECT_EQ(words(*find(events, pointer_, 6)).at(0), 0u);
    EXPECT_EQ(words(*find(events, pointer_, 9)), (std::vector<std::uint32_t>{0, 120}));
    display_->scroll(0, 7, true);
    events = exchange();
    EXPECT_EQ(words(*find(events, pointer_, 6)).at(0), 2u);
    EXPECT_EQ(find(events, pointer_, 9), nullptr);
    EXPECT_EQ(words(*find(events, pointer_, 4)).at(2), 7u * 256);
}

TEST_F(PanelTest, KeysOnlyReachAFocusedVisiblePage) {
    const Window w = window();
    paint(w.surface, 200, 100, kRed);
    exchange();
    display_->key(30, true);
    display_->set_focused(true);
    EXPECT_EQ(find(exchange(), keyboard_, 1), nullptr);
    display_->set_visible(true);
    auto events = exchange();
    ASSERT_NE(find(events, keyboard_, 1), nullptr);
    EXPECT_EQ(words(*find(events, keyboard_, 1)).at(1), w.surface);
    display_->modifiers(kPanelControl, 0);
    display_->key(30, true);
    display_->key(30, true);
    events = exchange();
    EXPECT_EQ(words(*find(events, keyboard_, 4)).at(1), kPanelControl);
    EXPECT_EQ(std::ranges::count_if(events, [&](const Request& e) { return e.object == keyboard_ && e.opcode == 3; }),
              1);
    display_->set_focused(false);
    EXPECT_NE(find(exchange(), keyboard_, 2), nullptr);
}

TEST_F(PanelTest, FractionalScaleKeepsThePageSharp) {
    open({200, 100, 1.25});
    const Window w = window();
    const std::uint32_t viewporter = bind("wp_viewporter"), viewport = take();
    const std::uint32_t scales = bind("wp_fractional_scale_manager_v1"), scale = take();
    send(viewporter, 1).u32(viewport).u32(w.surface);
    send(scales, 1).u32(scale).u32(w.surface);
    const auto events = exchange();
    ASSERT_NE(find(events, scale, 0), nullptr);
    EXPECT_EQ(words(*find(events, scale, 0)).at(0), 150u);
    send(viewport, 2).i32(200).i32(100);
    paint(w.surface, 250, 125, kGreen);
    exchange();
    const auto pixels = picture(260, 130);
    EXPECT_EQ(pixels[124 * 260 + 249], kGreen);
    EXPECT_EQ(pixels[124 * 260 + 250], 0u);

    // A page that paints at a whole scale is fitted.
    paint(w.surface, 400, 200, kRed);
    exchange();
    const auto fitted = picture(260, 130);
    EXPECT_EQ(fitted[124 * 260 + 249], kRed);
    EXPECT_EQ(fitted[124 * 260 + 250], 0u);
}

TEST_F(PanelTest, ClipboardGoesBothWays) {
    const std::uint32_t manager = bind("wl_data_device_manager"), device = take();
    send(manager, 1).u32(device).u32(seat_);
    const Window w = window();
    paint(w.surface, 200, 100, kRed);
    clipboard_ = "from the app";
    display_->set_visible(true);
    display_->set_focused(true);
    auto events = exchange();
    ASSERT_NE(find(events, device, 5), nullptr);
    const std::uint32_t offer = words(*find(events, device, 5)).at(0);
    display_->key(46, true);
    const std::uint32_t pressed = words(*find(exchange(), keyboard_, 3)).at(0);
    int ends[2];
    ASSERT_EQ(::pipe2(ends, O_CLOEXEC), 0);
    UniqueFd read_end(ends[0]);
    send(offer, 1).string("text/plain").fd(UniqueFd(ends[1]));
    exchange();
    exchange();
    char text[64];
    EXPECT_EQ(std::string(text, static_cast<std::size_t>(::read(read_end.get(), text, sizeof text))), "from the app");

    const std::uint32_t source = take();
    send(manager, 0).u32(source);
    send(source, 0).string("text/plain;charset=utf-8");
    send(device, 1).u32(source).u32(pressed);
    events = exchange();
    ASSERT_NE(find(events, source, 1), nullptr);
    {
        ASSERT_EQ(wire_->fds().empty(), false);
        const UniqueFd out = std::move(wire_->fds().back());
        ASSERT_EQ(::write(out.get(), "from the page", 13), 13);
    }
    exchange();
    exchange();
    EXPECT_EQ(clipboard_, "from the page");

    // Its own text stays its own until something else is copied.
    display_->set_focused(false);
    display_->set_focused(true);
    EXPECT_EQ(find(exchange(), source, 2), nullptr);
    clipboard_ = "newer";
    display_->set_focused(false);
    display_->set_focused(true);
    EXPECT_NE(find(exchange(), source, 2), nullptr);
}

TEST_F(PanelTest, ACopiedPictureLeavesThePanelAsAPng) {
    const std::uint32_t manager = bind("wl_data_device_manager"), device = take();
    send(manager, 1).u32(device).u32(seat_);
    const Window w = window();
    paint(w.surface, 200, 100, kRed);
    display_->set_visible(true);
    display_->set_focused(true);
    exchange();
    display_->key(46, true);
    const std::uint32_t pressed = words(*find(exchange(), keyboard_, 3)).at(0);
    const std::uint32_t source = take();
    send(manager, 0).u32(source);
    // WebKit offers a picture's address too.
    for (const char* type : {"text/plain", "text/html", "image/png"}) send(source, 0).string(type);
    send(device, 1).u32(source).u32(pressed);
    const auto events = exchange();
    ASSERT_NE(find(events, source, 1), nullptr);
    {
        ASSERT_FALSE(wire_->fds().empty());
        const UniqueFd out = std::move(wire_->fds().back());
        ASSERT_EQ(::write(out.get(), "\x89PNG\0", 5), 5);
    }
    exchange();
    exchange();
    EXPECT_EQ(image_, std::string("\x89PNG\0", 5));
    EXPECT_EQ(clipboard_, "");
}

TEST_F(PanelTest, OnlyAPageInUseCopies) {
    const std::uint32_t manager = bind("wl_data_device_manager"), device = take();
    send(manager, 1).u32(device).u32(seat_);
    const Window w = window();
    paint(w.surface, 200, 100, kRed);
    display_->set_visible(true);
    display_->motion(5, 5);
    exchange();
    const auto copies = [&](std::uint32_t serial) {
        const std::uint32_t source = take();
        send(manager, 0).u32(source);
        send(source, 0).string("text/plain");
        send(device, 1).u32(source).u32(serial);
        const auto events = exchange();
        const bool taken = find(events, source, 1) != nullptr;
        EXPECT_NE(taken, find(events, source, 2) != nullptr) << "a refused page is told so";
        return taken;
    };
    const auto click = [&] {
        display_->button(0x110, true);
        const std::uint32_t serial = words(*find(exchange(), pointer_, 3)).at(0);
        display_->button(0x110, false);
        return serial;
    };
    EXPECT_FALSE(copies(1)) << "nobody is using the page";

    // The click that brings the keys to the page may be told to it first.
    const std::uint32_t first = click();
    display_->set_focused(true);
    exchange();
    EXPECT_TRUE(copies(first));
    display_->key(46, true);
    EXPECT_TRUE(copies(words(*find(exchange(), keyboard_, 3)).at(0)));

    display_->set_focused(false);
    exchange();
    EXPECT_FALSE(copies(first)) << "the keys are elsewhere";
    display_->set_focused(true);
    exchange();
    EXPECT_FALSE(copies(first)) << "not used since the keys came back";
    EXPECT_TRUE(copies(click()));
}

TEST_F(PanelTest, OnlyAPageInUseReadsTheClipboard) {
    const std::uint32_t manager = bind("wl_data_device_manager"), device = take();
    send(manager, 1).u32(device).u32(seat_);
    const Window w = window();
    paint(w.surface, 200, 100, kRed);
    clipboard_ = "secret";
    display_->set_visible(true);
    display_->set_focused(true);
    const auto events = exchange();
    ASSERT_NE(find(events, device, 5), nullptr);
    const std::uint32_t offer = words(*find(events, device, 5)).at(0);
    const auto reads = [&] {
        int ends[2];
        EXPECT_EQ(::pipe2(ends, O_CLOEXEC), 0);
        const UniqueFd read_end(ends[0]);
        send(offer, 1).string("text/plain").fd(UniqueFd(ends[1]));
        exchange();
        exchange();
        char text[64];
        return std::string(text, static_cast<std::size_t>(std::max<ssize_t>(0, ::read(ends[0], text, sizeof text))));
    };
    EXPECT_EQ(reads(), "") << "not used yet";
    display_->key(47, true);
    EXPECT_EQ(reads(), "secret");
    display_->set_focused(false);
    EXPECT_EQ(reads(), "") << "the keys are elsewhere";
}

TEST_F(PanelTest, ARefusedCopyLeavesTheClipboardToPaste) {
    const std::uint32_t manager = bind("wl_data_device_manager"), device = take(), source = take();
    send(manager, 1).u32(device).u32(seat_);
    const Window w = window();
    paint(w.surface, 200, 100, kRed);
    clipboard_ = "mine";
    display_->set_visible(true);
    display_->set_focused(true);
    exchange();
    send(manager, 0).u32(source);
    send(source, 0).string("text/plain");
    send(device, 1).u32(source).u32(0);
    const auto events = exchange();
    EXPECT_NE(find(events, source, 2), nullptr);
    EXPECT_NE(find(events, device, 5), nullptr) << "the page dropped the last offer when it copied";
    EXPECT_EQ(clipboard_, "mine");
}

TEST_F(PanelTest, CursorShapesReachTheApp) {
    const Window w = window();
    paint(w.surface, 200, 100, kRed);
    const std::uint32_t shapes = bind("wp_cursor_shape_manager_v1"), device = take();
    send(shapes, 1).u32(device).u32(pointer_);
    exchange();
    display_->motion(5, 5);
    send(device, 1).u32(1).u32(4);
    exchange();
    EXPECT_EQ(cursor_, 4u);
}

TEST_F(PanelTest, AnInputMethodTypesIntoTheFocusedField) {
    const Window w = window();
    paint(w.surface, 200, 100, kRed);
    const std::uint32_t field = take();
    send(bind("zwp_text_input_manager_v3"), 1).u32(field).u32(seat_);
    exchange();
    display_->set_visible(true);
    display_->set_focused(true);
    auto events = exchange();
    ASSERT_NE(find(events, field, 0), nullptr);
    EXPECT_EQ(words(*find(events, field, 0)).at(0), w.surface);
    display_->compose("a", 1, 1);
    EXPECT_TRUE(exchange().empty()) << "no field has asked for it";

    const auto enable = [&](std::uint32_t purpose) {
        send(field, 1);
        send(field, 5).u32(0).u32(purpose);
        send(field, 6).i32(20).i32(30).i32(0).i32(16);
    };
    enable(0);
    exchange();
    EXPECT_FALSE(display_->caret()) << "counts from the commit";
    send(field, 7);
    exchange();
    EXPECT_EQ(display_->caret(), (Box{20, 30, 21, 46}));

    display_->compose("\u304b", 0, 3);
    events = exchange();
    ASSERT_NE(find(events, field, 2), nullptr);
    EXPECT_EQ(words(*find(events, field, 2)), (std::vector<std::uint32_t>{4, 0x008b81e3, 0, 3}));
    ASSERT_NE(find(events, field, 5), nullptr);
    EXPECT_EQ(words(*find(events, field, 5)).at(0), 1u) << "answers the commit it has seen";
    display_->insert("\u304b");
    events = exchange();
    EXPECT_NE(find(events, field, 3), nullptr);
    EXPECT_NE(find(events, field, 5), nullptr);

    std::string dictated, typed;
    for (int i = 0; i < 3000; ++i) dictated += "\u304b";
    display_->insert(dictated);
    std::vector<std::uint16_t> steps;
    for (int i = 0; i < 4; ++i) {
        for (const Request& event : exchange()) {
            if (event.object != field) continue;
            steps.push_back(event.opcode);
            if (event.opcode != 3) continue;
            panel::Arguments in(event.arguments, wire_->fds());
            const std::string piece = in.string();
            EXPECT_EQ(piece.size() % 3, 0u) << "a character is never cut";
            typed += piece;
        }
    }
    EXPECT_TRUE(typed == dictated) << typed.size() << " of " << dictated.size() << " bytes";
    EXPECT_EQ(steps, (std::vector<std::uint16_t>{3, 5, 3, 5, 3, 5}));

    enable(8);
    send(field, 7);
    exchange();
    EXPECT_FALSE(display_->caret()) << "a password";
    enable(0);
    send(field, 7);
    exchange();
    EXPECT_TRUE(display_->caret());
    display_->set_focused(false);
    EXPECT_NE(find(exchange(), field, 1), nullptr);
    EXPECT_FALSE(display_->caret());
    EXPECT_TRUE(display_->alive());
}

TEST_F(PanelTest, WrongRequestsEndTheConnection) {
    send(4000, 0);
    exchange();
    EXPECT_FALSE(display_->alive());

    open({200, 100, 1});
    EXPECT_TRUE(display_->alive());
    send(compositor_, 0).u32(take()).u32(5);
    exchange();
    EXPECT_FALSE(display_->alive());

    // A buffer past the end of its memory.
    open({200, 100, 1});
    const std::uint32_t pool = take();
    send(shm_, 0).u32(pool).fd(UniqueFd(::memfd_create("panel-test", MFD_CLOEXEC))).i32(100);
    send(pool, 0).u32(take()).i32(0).i32(10).i32(10).i32(40).u32(0);
    exchange();
    EXPECT_FALSE(display_->alive());

    // Memory that ends before the size its owner gave.
    open({200, 100, 1});
    const Window w = window();
    const std::uint32_t short_one = buffer(200, 100, kRed, true);
    send(w.surface, 1).u32(short_one).i32(0).i32(0);
    send(w.surface, 6);
    exchange();
    EXPECT_FALSE(display_->alive());

    // A pipe is no shared memory: reading it could wait forever.
    open({200, 100, 1});
    int ends[2];
    ASSERT_EQ(::pipe2(ends, O_CLOEXEC), 0);
    const UniqueFd other(ends[1]);
    send(shm_, 0).u32(take()).fd(UniqueFd(ends[0])).i32(100);
    exchange();
    EXPECT_FALSE(display_->alive());
}

TEST(PanelPositionerTest, FlipsThenSlidesThenShrinks) {
    panel::Positioner p;
    p.width = 100, p.height = 50;
    p.anchor = {0, 80, 20, 90};
    p.anchor_edge = 2, p.gravity = 2;
    EXPECT_EQ(p.place({0, 0, 200, 100}), (Box{-40, 90, 60, 140}));
    p.adjustment = 1 | 8;
    EXPECT_EQ(p.place({0, 0, 200, 100}), (Box{0, 30, 100, 80}));
    p.height = 500;
    p.adjustment = 2 | 32;
    EXPECT_EQ(p.place({0, 0, 200, 100}).y0, 0);
    EXPECT_EQ(p.place({0, 0, 200, 100}).y1, 100);
}

TEST(PanelKeysTest, MacKeysBecomeLinuxKeysAndCommandIsControl) {
    EXPECT_EQ(linux_key(0x00), 30u);
    EXPECT_EQ(linux_key(55), 29u);
    EXPECT_EQ(linux_key(59), 125u);
    EXPECT_EQ(linux_key(10), 86u);
    EXPECT_EQ(linux_key(110), 127u);
    EXPECT_EQ(linux_key(114), 110u);
    EXPECT_EQ(linux_key(0xffff), std::nullopt);
    const std::string keymap =
        panel_keymap([](std::uint32_t key) { return key == 0 ? KeyLevels{'q', 'Q', 0, 0} : KeyLevels{}; });
    EXPECT_NE(keymap.find("xkb_keymap"), std::string::npos);
    if (const char* path = std::getenv("NIGHTCAP_TEST_KEYMAP_OUT")) {
        std::FILE* const out = std::fopen(path, "w");
        ASSERT_NE(out, nullptr);
        std::fputs(keymap.c_str(), out);
        std::fclose(out);
    }
}

TEST_F(PanelTest, ANewKeymapReachesAnOpenPageOnce) {
    open({200, 100, 1});
    display_->set_visible(true);
    display_->set_focused(true);
    paint(window().surface, 200, 100, kRed);
    exchange();
    display_->modifiers(kPanelShift, 0);
    exchange();
    display_->set_keymap("another");
    const auto events = exchange();
    ASSERT_NE(find(events, keyboard_, 0), nullptr);
    EXPECT_EQ(words(*find(events, keyboard_, 0)), (std::vector<std::uint32_t>{1, sizeof "another"}));
    ASSERT_NE(find(events, keyboard_, 4), nullptr) << "a new keymap starts with nothing held";
    EXPECT_EQ(words(*find(events, keyboard_, 4)).at(1), kPanelShift);
    display_->set_keymap("another");
    EXPECT_EQ(find(exchange(), keyboard_, 0), nullptr);
}

TEST(PanelKeysTest, ComposeTakesTheKeyItIsPutOn) {
    const auto keymap_with_compose_on = [](std::uint32_t compose) {
        return panel_keymap([=](std::uint32_t key) { return key == compose ? KeyLevels{kComposeKey} : KeyLevels{}; });
    };
    const std::string plain = keymap_with_compose_on(0xffff);
    EXPECT_NE(plain.find("key <K100> { type = \"ONE\", [ ISO_Level3_Shift ] }"), std::string::npos);
    EXPECT_NE(plain.find("modifier_map Mod5 { <K100> };"), std::string::npos);
    EXPECT_NE(plain.find("modifier_map Control { <K29>, <K97> };"), std::string::npos);
    const std::string right_alt = keymap_with_compose_on(61);
    EXPECT_NE(right_alt.find("key <K100> { type = \"ONE\", [ Multi_key ] }"), std::string::npos) << right_alt;
    EXPECT_EQ(right_alt.find("modifier_map Mod5"), std::string::npos) << right_alt;
    EXPECT_NE(keymap_with_compose_on(54).find("modifier_map Control { <K29> };"), std::string::npos);
}

TEST_F(PanelTest, ADeadKeyStaysDeadInTheKeymap) {
    const std::string keymap = panel_keymap([](std::uint32_t key) {
        return key == 24 ? KeyLevels{kDeadKey | 0xfe51, kDeadKey | 0xfe50, 0, '~'} : KeyLevels{};
    });
    EXPECT_NE(keymap.find("[ 0xfe51, 0xfe50, NoSymbol, U007E ]"), std::string::npos) << keymap;
}

}  // namespace
}  // namespace nightcap::webview
