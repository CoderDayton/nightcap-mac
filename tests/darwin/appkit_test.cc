// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#ifdef NIGHTCAP_HAVE_METAL
#include <SDL3/SDL.h>

#include "darwin/graphics/metal.h"
#endif

#include <unistd.h>

#include <chrono>
#include <future>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "darwin/appkit/ak.h"
#include "darwin/appkit/keyboard.h"
#include "darwin/objc/objc_runtime.h"
#include "nightcap/darwin/appkit.h"
#include "nightcap/darwin/carbon.h"
#include "nightcap/darwin/coregraphics.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/platform/mac_keys.h"
#include "probe_image.h"
#include "test_backends.h"

namespace nightcap::darwin {
namespace {

using testing::probe;

class DarwinAppKit : public ::testing::Test {
protected:
    static appkit::HeadlessBackend* backend() {
        return static_cast<appkit::HeadlessBackend*>(
            testing::TestBackends::Use("headless", [] { return std::make_unique<appkit::HeadlessBackend>(); }));
    }

    void SetUp() override {
        backend();
        attach_thread();
        linker_ = new loader::Linker({});
        linker_->add_host_library(make_libsystem());
        linker_->add_host_library(make_libobjc());
        linker_->add_host_library(make_foundation());
        linker_->add_host_library(make_corefoundation());
        linker_->add_host_library(make_coregraphics());
        linker_->add_host_library(make_appkit());
        linker_->add_host_library(make_quartzcore());
        attach_objc(*linker_);
        const Result<void> loaded =
            linker_->load_executable(std::filesystem::path(NIGHTCAP_DARWIN_FIXTURE_DIR) / "appkit_probe");
        ASSERT_TRUE(loaded) << loaded.error().message;
        set_loaded_images(linker_->images());
        set_linker(linker_);
        char* argv[] = {const_cast<char*>("appkit_probe"), nullptr};
        char* envp[] = {nullptr};
        const Result<void> initialized = linker_->run_initializers(1, argv, envp);
        ASSERT_TRUE(initialized) << initialized.error().message;
        window_ = call("_probe_setup");
    }

    int call(const char* name) {
        const auto fn = probe<int (*)()>(linker_, name);
        return fn != nullptr ? fn() : -1;
    }

    void deliver(appkit::RawEvent event) {
        event.window = window_;
        backend()->inject(std::move(event));
        call("_probe_pump");
    }

    loader::Linker* linker_ = nullptr;
    int window_ = 0;
};

// The client reads these as NSString* constants; an unexported one binds to a code stub and crashes the first retain.
TEST(DarwinConstants, ClientNotificationNamesAndErrorDomainsAreStrings) {
    const loader::HostLibrary foundation = make_foundation();
    const loader::HostLibrary appkit = make_appkit();
    const std::pair<const loader::HostLibrary*, const char*> names[] = {
        {&appkit, "NSWindowWillCloseNotification"},
        {&foundation, "NSCocoaErrorDomain"},
        {&foundation, "NSPOSIXErrorDomain"},
        {&foundation, "NSURLErrorDomain"}};
    for (const auto& [library, name] : names) {
        const auto address = library->find(std::string("_") + name);
        ASSERT_TRUE(address.has_value()) << name;
        const objc::Id value = *reinterpret_cast<const objc::Id*>(*address);
        EXPECT_STREQ(objc::send<const char*>(value, objc::sel_register("UTF8String")), name);
    }
}

TEST_F(DarwinAppKit, TitledWindowsAddATitleBarToTheFrame) { EXPECT_EQ(call("_probe_frame_height"), 328); }
TEST_F(DarwinAppKit, UnimplementedMethodsTakeTheirArguments) {
    EXPECT_EQ(call("_probe_unimplemented_method_takes_arguments"), 1);
}

TEST_F(DarwinAppKit, DisplayLinksTickOnTheRunLoopUntilInvalidated) { EXPECT_EQ(call("_probe_display_link_ticks"), 1); }
TEST_F(DarwinAppKit, DelayedPerformsRunOnTheLoopUnlessCancelled) { EXPECT_EQ(call("_probe_perform_after_delay"), 1); }
TEST_F(DarwinAppKit, ButtonCellsKeepTheirControlView) { EXPECT_EQ(call("_probe_button_cell"), 1); }
TEST_F(DarwinAppKit, SystemColorsConvertToRgb) { EXPECT_EQ(call("_probe_system_colors"), 1); }
TEST_F(DarwinAppKit, HitTestFindsTheTopmostVisibleView) { EXPECT_EQ(call("_probe_hit_test"), 1); }
TEST_F(DarwinAppKit, DocumentWindowsKeepTheirState) { EXPECT_EQ(call("_probe_window_state"), 1); }
TEST_F(DarwinAppKit, ModalSessionsStopWithTheirCode) { EXPECT_EQ(call("_probe_modal_session"), 1); }
TEST_F(DarwinAppKit, StudioDialogsSleepUntilSomethingHappens) {
    use_host_displays(true);
    EXPECT_EQ(call("_probe_dialog_waits"), 20);
    use_host_displays(false);
}
TEST_F(DarwinAppKit, ThePlayerNeverWaitsForAnEvent) { EXPECT_EQ(call("_probe_dialog_waits"), 0); }
TEST_F(DarwinAppKit, SheetsCallTheirHandlerOnEnd) { EXPECT_EQ(call("_probe_sheet"), 1); }
TEST_F(DarwinAppKit, DragSessionsEndOnTheMainQueue) { EXPECT_EQ(call("_probe_drag_session"), 1); }
TEST_F(DarwinAppKit, VisibleRectIsClippedByAncestors) { EXPECT_EQ(call("_probe_visible_rect"), 1); }
TEST_F(DarwinAppKit, StudioMeasuresAFlippedRectFromItsFarEdge) {
    use_host_displays(true);
    EXPECT_EQ(call("_probe_flipped_rect"), 40);
    EXPECT_EQ(call("_probe_flipped_visible_height"), 100);
    use_host_displays(false);
}
TEST_F(DarwinAppKit, ThePlayersFlippedRectsMoveByTheirOrigin) { EXPECT_EQ(call("_probe_flipped_rect"), 80); }
TEST_F(DarwinAppKit, ColorsConvertBetweenModels) { EXPECT_EQ(call("_probe_color_conversion"), 1); }
TEST_F(DarwinAppKit, SystemColorsOutliveTheirPool) { EXPECT_EQ(call("_probe_shared_system_colors"), 1); }
TEST_F(DarwinAppKit, NamedPasteboardsStayPrivate) { EXPECT_EQ(call("_probe_private_pasteboard"), 1); }

TEST_F(DarwinAppKit, DisplayLinksHonourPreferredRateAndPause) { EXPECT_EQ(call("_probe_display_link_rate"), 1); }

TEST_F(DarwinAppKit, TheAppLoopSleepsThroughTheLastMillisecondBeforeATimer) {
    const auto cpu_ms = [] {
        timespec t{};
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
        return static_cast<double>(t.tv_sec) * 1e3 + static_cast<double>(t.tv_nsec) / 1e6;
    };
    const auto wall_start = std::chrono::steady_clock::now();
    const double cpu_start = cpu_ms();
    EXPECT_EQ(call("_probe_run_with_timer"), 40);
    const double cpu = cpu_ms() - cpu_start;
    const double wall =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - wall_start).count();
    EXPECT_LT(cpu, wall * 0.1) << "the loop used " << cpu << " ms of CPU in " << wall << " ms";
}

TEST_F(DarwinAppKit, AWidgetBackingStoreReachesTheWindowCanvas) {
    ASSERT_EQ(call("_probe_widget_flush"), 15);
    const std::optional<ak::FocusTarget> target = ak::focus_target();
    ASSERT_TRUE(target);
    EXPECT_EQ(target->pixels[0], 0xffff0000u);
    call("_probe_widget_flush_end");
}

TEST_F(DarwinAppKit, AFlushDamagesOnlyThePixelsItChanges) {
    constexpr int kWidth = 900, kHeight = 700;
    std::vector<std::uint32_t> store(std::size_t{kWidth} * kHeight, 0xff102030u);
    const auto flush = probe<int (*)(std::uint32_t*, int, int, int, int, int, int)>(linker_, "_probe_flush_piece");
    const auto damaged = [&](int x, int y, int across, int down) {
        EXPECT_EQ(flush(store.data(), kWidth, kHeight, x, y, across, down), 1);
        const std::optional<ak::FocusTarget> target = ak::focus_target();
        std::vector<graphics::Box> boxes;
        if (target) {
            boxes = target->damage->boxes();
            target->damage->Clear();
            EXPECT_EQ(target->pixels[y * target->width + x], store[static_cast<std::size_t>(y * kWidth + x)]);
        }
        call("_probe_widget_flush_end");
        return boxes;
    };
    damaged(0, 0, 400, 300);
    EXPECT_TRUE(damaged(0, 0, 400, 300).empty());
    for (int y = 20; y < 24; ++y) store[static_cast<std::size_t>(y * kWidth + 50)] = 0xffffffffu;
    EXPECT_EQ(damaged(10, 10, 200, 40), (std::vector<graphics::Box>{{10, 20, 210, 24}}));
    EXPECT_EQ(call("_probe_stores_released"), 3);
}

TEST_F(DarwinAppKit, AStudioWindowThatIsNotOpaqueIsClearWhereNothingDraws) {
    const auto empty_pixel = [this] {
        call("_probe_pump");
        EXPECT_EQ(call("_probe_focus_content"), 1);
        const std::optional<ak::FocusTarget> target = ak::focus_target();
        const std::uint32_t found = target ? target->pixels[0] : 1;
        call("_probe_widget_flush_end");
        return found;
    };
    call("_probe_painter_add");
    EXPECT_EQ(empty_pixel(), 0xff000000u);
    ASSERT_EQ(call("_probe_window_clear"), 0);
    EXPECT_EQ(empty_pixel(), 0xff000000u);
    use_host_displays(true);
    empty_pixel();
    EXPECT_EQ(empty_pixel(), 0u);
    use_host_displays(false);
}

TEST_F(DarwinAppKit, AWidgetLeavesNothingWhereItNoLongerIs) {
    constexpr std::uint32_t kRed = 0xffff0000u, kBlack = 0xff000000u;
    // The content is 400x300; the widget covers rows 270 to 289 of the canvas.
    const auto pixel = [this](int x) {
        call("_probe_pump");
        EXPECT_EQ(call("_probe_focus_content"), 1);
        const std::optional<ak::FocusTarget> target = ak::focus_target();
        const std::uint32_t found = target ? target->pixels[280 * target->width + x] : 0;
        call("_probe_widget_flush_end");
        return found;
    };
    call("_probe_painter_add");
    ASSERT_EQ(pixel(15), kRed);
    call("_probe_painter_hide");
    EXPECT_EQ(pixel(15), kBlack);
    call("_probe_painter_show");
    EXPECT_EQ(pixel(15), kRed);
    call("_probe_painter_move");
    EXPECT_EQ(pixel(15), kBlack);
    EXPECT_EQ(pixel(105), kRed);
    call("_probe_painter_remove");
    EXPECT_EQ(pixel(105), kBlack);
}

TEST_F(DarwinAppKit, AStudioWidgetShowsAgainOnceWhatCoveredItTurnsClearOrGoes) {
    constexpr std::uint32_t kRed = 0xffff0000u, kBlue = 0xff0000ffu;
    const auto pixel = [this] {
        call("_probe_pump");
        EXPECT_EQ(call("_probe_focus_content"), 1);
        const std::optional<ak::FocusTarget> target = ak::focus_target();
        const std::uint32_t found = target ? target->pixels[280 * target->width + 15] : 0;
        call("_probe_widget_flush_end");
        return found;
    };
    use_host_displays(true);
    call("_probe_painter_add");
    ASSERT_EQ(pixel(), kRed);
    call("_probe_cover_add");
    ASSERT_EQ(pixel(), kBlue);
    call("_probe_cover_draw");
    EXPECT_EQ(pixel(), kBlue);
    call("_probe_cover_draw_clear");
    EXPECT_EQ(pixel(), kRed);
    call("_probe_cover_draw");
    EXPECT_EQ(pixel(), kBlue);
    call("_probe_cover_hide");
    EXPECT_EQ(pixel(), kRed);
    use_host_displays(false);
}

TEST_F(DarwinAppKit, ContentViewFillsTheContentRect) {
    EXPECT_EQ(call("_probe_content_width"), 400);
    EXPECT_EQ(call("_probe_content_height"), 300);
    EXPECT_EQ(call("_probe_view_has_window"), 1);
}

TEST_F(DarwinAppKit, BackingSizeBeforeAttachmentAndAfterResize) {
    struct Display : appkit::HeadlessBackend {
        double scale = 1;
        double window_scale(int window) override { return window == 0 ? 2 : scale; }
    };
    const auto pixels = probe<int (*)(int)>(linker_, "_probe_content_backing");
    ASSERT_NE(pixels, nullptr);
    auto display = std::make_unique<Display>();
    Display& host = *display;
    auto previous = set_appkit_backend(std::move(display));
    EXPECT_EQ(call("_probe_detached_backing_width"), 800);
    const auto resize = [&](double scale, int width, int height, int pixel_width, int pixel_height) {
        host.scale = scale;
        appkit::RawEvent event;
        event.kind = appkit::EventKind::kWindowResized;
        event.dx = width;
        event.dy = height;
        deliver(event);
        EXPECT_EQ(pixels(0), pixel_width);
        EXPECT_EQ(pixels(1), pixel_height);
        EXPECT_EQ(call("_probe_frame_height"), height + 28);
    };
    resize(1.5, 1707, 999, 2561, 1499);
    resize(1.5, 1280, 720, 1920, 1080);
    resize(1.25, 1705, 999, 2131, 1249);
    resize(1.75, 514, 518, 900, 907);
    resize(4.0F / 3, 560, 562, 747, 749);
    resize(2, 1280, 732, 2560, 1464);
    resize(1, 1707, 999, 1707, 999);
    // A new scale at the same size, as after a move to another screen.
    host.scale = 1.5;
    appkit::RawEvent change;
    change.kind = appkit::EventKind::kWindowScale;
    deliver(change);
    EXPECT_EQ(pixels(0), 2561);
    EXPECT_EQ(pixels(1), 1499);
    set_appkit_backend(std::move(previous));
}

TEST_F(DarwinAppKit, MakeKeyAndOrderFrontMakesTheWindowKey) { EXPECT_EQ(call("_probe_is_key"), 1); }

TEST_F(DarwinAppKit, TheAppResignsWhenItsLastWindowLosesFocusAndReturnsWithIt) {
    ASSERT_EQ(call("_probe_activity_setup"), 1);
    appkit::RawEvent blur;
    blur.kind = appkit::EventKind::kWindowBlur;
    deliver(blur);
    EXPECT_EQ(call("_probe_is_key"), 0);
    EXPECT_EQ(call("_probe_is_active"), 1) << "another of its windows may take focus next";
    call("_probe_pump");
    EXPECT_EQ(call("_probe_is_active"), 0);
    EXPECT_EQ(call("_probe_resigned_active"), 1);
    call("_probe_pump");
    EXPECT_EQ(call("_probe_resigned_active"), 1);
    appkit::RawEvent focus;
    focus.kind = appkit::EventKind::kWindowFocus;
    deliver(focus);
    EXPECT_EQ(call("_probe_is_active"), 1);
    EXPECT_EQ(call("_probe_became_active"), 1);
    EXPECT_EQ(call("_probe_resigned_active"), 1);
}

TEST_F(DarwinAppKit, FocusMovingBetweenTheAppsWindowsKeepsItActive) {
    ASSERT_EQ(call("_probe_activity_setup"), 1);
    appkit::RawEvent blur;
    blur.kind = appkit::EventKind::kWindowBlur;
    backend()->inject([&] {
        appkit::RawEvent e = blur;
        e.window = window_;
        return e;
    }());
    appkit::RawEvent focus;
    focus.kind = appkit::EventKind::kWindowFocus;
    deliver(focus);
    EXPECT_EQ(call("_probe_is_active"), 1);
    EXPECT_EQ(call("_probe_resigned_active"), 0);
}

TEST_F(DarwinAppKit, FocusMovingAcrossTwoPumpsKeepsItActive) {
    ASSERT_EQ(call("_probe_activity_setup"), 1);
    appkit::RawEvent blur;
    blur.kind = appkit::EventKind::kWindowBlur;
    deliver(blur);
    appkit::RawEvent focus;
    focus.kind = appkit::EventKind::kWindowFocus;
    deliver(focus);
    call("_probe_pump");
    EXPECT_EQ(call("_probe_is_active"), 1);
    EXPECT_EQ(call("_probe_resigned_active"), 0);
    EXPECT_EQ(call("_probe_became_active"), 0) << "it never left";
}

TEST_F(DarwinAppKit, ViewPointConversionWalksTheSuperviews) { EXPECT_EQ(call("_probe_view_conversion"), 1196); }

TEST_F(DarwinAppKit, MouseDownReachesTheViewInBottomLeftCoordinates) {
    appkit::RawEvent down;
    down.kind = appkit::EventKind::kMouseDown;
    down.x = 100;
    down.y = 50;
    deliver(down);
    EXPECT_EQ(call("_probe_mouse_downs"), 1);
    EXPECT_EQ(call("_probe_mouse_x"), 100);
    EXPECT_EQ(call("_probe_mouse_y"), 250);
    EXPECT_EQ(call("_probe_first_responder_is_view"), 1);
}

TEST_F(DarwinAppKit, AFreedFirstResponderHandsItsPlaceToTheWindow) {
    EXPECT_EQ(call("_probe_first_responder_freed"), 1);
    EXPECT_EQ(call("_probe_first_responder_outlives_window"), 1);
}

TEST_F(DarwinAppKit, AViewStudioRemovesLosesTheFocusAtOnceAndAMovedOneKeepsIt) {
    use_host_displays(true);
    EXPECT_EQ(call("_probe_first_responder_removed"), 11);
    use_host_displays(false);
}

TEST_F(DarwinAppKit, AViewThePlayerMovesMayTakeTheFocus) {
    EXPECT_EQ(call("_probe_first_responder_taken_in_a_move"), 11);
}

TEST_F(DarwinAppKit, ViewsThatOutliveTheirWindowForgetIt) { EXPECT_EQ(call("_probe_views_outlive_window"), 1); }

TEST_F(DarwinAppKit, KeyDownGoesToTheFirstResponderWithAMacKeyCode) {
    appkit::RawEvent down;
    down.kind = appkit::EventKind::kMouseDown;
    down.x = 10;
    down.y = 10;
    deliver(down);
    appkit::RawEvent key;
    key.kind = appkit::EventKind::kKeyDown;
    key.key = 36;
    deliver(key);
    EXPECT_EQ(call("_probe_key_total"), 36);
}

// Qt's text boxes know Ctrl+C by the character on the key press.
TEST_F(DarwinAppKit, ShortcutsHaveTheirLatinLetterOnACyrillicLayoutInStudio) {
    appkit::RawEvent down;
    down.kind = appkit::EventKind::kMouseDown;
    down.x = down.y = 10;
    deliver(down);
    backend()->typed = {{8, {0x441, 0x421}}};
    const auto press = [&](std::uint32_t modifiers) {
        appkit::RawEvent key;
        key.kind = appkit::EventKind::kKeyDown;
        key.key = 8;
        key.text = "с";
        key.modifiers = modifiers;
        deliver(key);
        return call("_probe_key_character");
    };
    use_host_displays(true);
    forget_keyboard_layout();
    EXPECT_EQ(press(platform::kMacFlagCommand), 'c');
    EXPECT_EQ(press(0), 0x441);
    use_host_displays(false);
    EXPECT_EQ(press(platform::kMacFlagCommand), 0x441) << "the Player's keys stay as they were";
    forget_keyboard_layout();
}

// Qt looks up no shortcut for a key without a character.
TEST_F(DarwinAppKit, AShortcutOnADeadKeyCarriesItsAccentInStudio) {
    appkit::RawEvent down;
    down.kind = appkit::EventKind::kMouseDown;
    down.x = down.y = 10;
    deliver(down);
    backend()->typed = {{0, {'a', 'A'}}, {6, {'z', 'Z'}}};
    backend()->dead = {{41, {0xfe50, 0xfe53}}};
    const auto press = [&](std::uint32_t modifiers) {
        appkit::RawEvent key;
        key.kind = appkit::EventKind::kKeyDown;
        key.key = 50;
        key.modifiers = modifiers;
        deliver(key);
        return call("_probe_key_character");
    };
    const int none = press(platform::kMacFlagCommand);
    use_host_displays(true);
    forget_keyboard_layout();
    EXPECT_NE(none, '`') << "the Player's keys stay as they were";
    EXPECT_EQ(press(platform::kMacFlagCommand), '`');
    EXPECT_EQ(press(platform::kMacFlagCommand | platform::kMacFlagShift), '~');
    EXPECT_EQ(press(0), none) << "typing an accent is left to the text input";
    use_host_displays(false);
    forget_keyboard_layout();
}

TEST_F(DarwinAppKit, TypingIntoATextViewInsertsTextAndTellsTheDelegate) {
    ASSERT_EQ(call("_probe_editor_setup"), 1);
    for (const char* text : {"h", "i", "!"}) {
        appkit::RawEvent key;
        key.kind = appkit::EventKind::kKeyDown;
        key.key = 4;
        key.text = text;
        deliver(key);
    }
    appkit::RawEvent erase;
    erase.kind = appkit::EventKind::kKeyDown;
    erase.key = 51;
    erase.text = "\x7f";
    deliver(erase);
    appkit::RawEvent arrow;
    arrow.kind = appkit::EventKind::kKeyDown;
    arrow.key = 123;
    arrow.text = "\xef\x9c\x82";
    deliver(arrow);
    EXPECT_EQ(call("_probe_editor_text"), 'h' * 256 + 'i');
    EXPECT_EQ(call("_probe_editor_selection_changes"), 4);
    EXPECT_EQ(call("_probe_editor_clear"), 0);
}

TEST_F(DarwinAppKit, APasteReachesTheFocusedViewInPlaceOfItsKey) {
    appkit::RawEvent down;
    down.kind = appkit::EventKind::kMouseDown;
    down.x = 10;
    down.y = 10;
    deliver(down);
    appkit::RawEvent paste;
    paste.kind = appkit::EventKind::kPaste;
    paste.key = 9;
    deliver(paste);
    EXPECT_EQ(call("_probe_pastes"), 1);
    EXPECT_EQ(call("_probe_key_total"), 0) << "the V press is used up by the paste, as a Mac menu shortcut's is";
}

TEST_F(DarwinAppKit, APasteIntoATextViewInsertsTheClipboardAsTyping) {
    ASSERT_EQ(call("_probe_editor_setup"), 1);
    backend()->set_clipboard("hi");
    appkit::RawEvent paste;
    paste.kind = appkit::EventKind::kPaste;
    deliver(paste);
    EXPECT_EQ(call("_probe_editor_text"), 'h' * 256 + 'i');
    EXPECT_EQ(call("_probe_pastes"), 0) << "the text view takes the paste before the view behind it";
}

TEST_F(DarwinAppKit, ViewLayersKeepTheirTreeAndProperties) { EXPECT_EQ(call("_probe_layer"), 127); }

std::vector<std::string>& queued_links() {
    static std::vector<std::string> links;
    return links;
}

std::vector<std::string> take_queued_links() { return std::exchange(queued_links(), {}); }

TEST_F(DarwinAppKit, LaunchLinksReachTheDelegateBetweenWillAndDidFinishLaunching) {
    const std::string cold =
        "roblox-player:1+launchmode:play+gameinfo:ticket+placelauncherurl:https%3A%2F%2Fwww.roblox.com";
    const std::string warm = "roblox://experiences/start?placeId=1818";
    reset_app_launch_for_testing();
    queued_links() = {cold};
    set_open_url_source(take_queued_links);
    EXPECT_EQ(call("_probe_launch"), 123);
    EXPECT_EQ(call("_probe_links_opened"), 1);
    EXPECT_EQ(call("_probe_last_link_length"), static_cast<int>(cold.size()));

    queued_links() = {warm};
    call("_probe_pump");
    EXPECT_EQ(call("_probe_links_opened"), 2);
    EXPECT_EQ(call("_probe_last_link_length"), static_cast<int>(warm.size()));
    set_open_url_source(nullptr);
}

// Qt takes links this way, and its delegate has no application:openURLs:.
TEST_F(DarwinAppKit, LinksReachAnAppThatRegisteredForTheAppleEvent) {
    const std::string cold = "roblox-studio-auth:/?code=cold", warm = "roblox-studio-auth:/?code=warm&state=1";
    reset_app_launch_for_testing();
    queued_links() = {cold};
    set_open_url_source(take_queued_links);
    EXPECT_EQ(call("_probe_launch_events"), 123);
    EXPECT_EQ(call("_probe_last_link_length"), static_cast<int>(cold.size()));

    queued_links() = {warm};
    call("_probe_pump");
    EXPECT_EQ(call("_probe_links_opened"), 2);
    EXPECT_EQ(call("_probe_last_link_length"), static_cast<int>(warm.size()));
    call("_probe_forget_events");
    set_open_url_source(nullptr);
}

TEST_F(DarwinAppKit, AnotherThreadCanBringTheAppToTheFront) {
    EXPECT_FALSE(bring_app_to_front(std::chrono::milliseconds(0))) << "nothing has run the main queue";
    std::future<bool> raised =
        std::async(std::launch::async, [] { return bring_app_to_front(std::chrono::seconds(5)); });
    while (raised.wait_for(std::chrono::milliseconds(1)) != std::future_status::ready) call("_probe_pump");
    EXPECT_TRUE(raised.get());
}

// Studio signs out, and takes a browser sign-in, only when it finds exactly one running Studio.
TEST_F(DarwinAppKit, StudioFindsItselfRunning) {
    const std::filesystem::path app =
        std::filesystem::temp_directory_path() / ("nightcap-running-" + std::to_string(::getpid()) + ".app");
    std::filesystem::create_directories(app / "Contents");
    std::ofstream(app / "Contents/Info.plist")
        << "<?xml version=\"1.0\"?><plist version=\"1.0\"><dict><key>CFBundleIdentifier</key>"
           "<string>com.example.studio</string></dict></plist>";
    set_main_bundle_path(app.string());
    EXPECT_EQ(call("_probe_running_self"), 0) << "the Player finds none";
    use_host_displays(true);
    EXPECT_EQ(call("_probe_running_self"), ::getpid());
    use_host_displays(false);
    set_main_bundle_path({});
    std::filesystem::remove_all(app);
}

TEST_F(DarwinAppKit, FilesFromTheDesktopReachTheDelegateAtLaunchAndLater) {
    const std::string cold = "/home/u/My place é.rbxl", warm = "/home/u/b.rbxlx";
    reset_app_launch_for_testing();
    queued_links() = {cold};
    set_open_file_source(take_queued_links);
    EXPECT_EQ(call("_probe_launch"), 123);
    EXPECT_EQ(call("_probe_links_opened"), 1);
    EXPECT_EQ(call("_probe_last_link_length"), static_cast<int>(cold.size()) - 1) << "é is two bytes and one character";

    queued_links() = {warm};
    call("_probe_pump");
    EXPECT_EQ(call("_probe_links_opened"), 2);
    EXPECT_EQ(call("_probe_last_link_length"), static_cast<int>(warm.size()));
    set_open_file_source(nullptr);
}

TEST_F(DarwinAppKit, ObserversHearAViewJoinAWindowUntilRemoved) { EXPECT_EQ(call("_probe_window_observed"), 3); }

TEST_F(DarwinAppKit, ScrollEventsCarryTheirDelta) {
    appkit::RawEvent scroll;
    scroll.kind = appkit::EventKind::kScroll;
    scroll.x = 5;
    scroll.y = 5;
    scroll.dy = 3;
    deliver(scroll);
    // Roblox halves a wheel's scrollingDeltaY (MacScrollWheelYGainThousandths = 500), so each tick is sent as
    // 2 to move one step, as on Windows.
    EXPECT_EQ(call("_probe_scroll_total"), 6);
    EXPECT_EQ(call("_probe_precise_scrolls"), 0);
}

// Qt counts any scroll that isn't precise as a whole wheel notch, and a precise pixel as a sixtieth of one.
TEST_F(DarwinAppKit, StudioScrollsAsFarAsTheFingersOrTheWheelMoved) {
    const auto scroll = [this](float notches, int times) {
        const int before = call("_probe_scroll_total"), precise = call("_probe_precise_scrolls");
        appkit::RawEvent event;
        event.kind = appkit::EventKind::kScroll;
        event.x = event.y = 5;
        event.dy = static_cast<double>(notches);
        for (int i = 0; i < times; ++i) deliver(event);
        return std::pair{call("_probe_scroll_total") - before, call("_probe_precise_scrolls") - precise};
    };
    use_host_displays(true);
    EXPECT_EQ(scroll(1, 3), (std::pair{6, 0})) << "a plain wheel";
    EXPECT_EQ(scroll(0.125F, 8), (std::pair{60, 8})) << "a notch in eight parts";
    EXPECT_EQ(scroll(-0.0301F, 100), (std::pair{-30, 30})) << "a slow touchpad, 0.3 pixels at a time";
    EXPECT_EQ(scroll(-2, 1), (std::pair{-20, 1})) << "whole numbers in the middle of a touch";
    use_host_displays(false);
    EXPECT_EQ(scroll(0.5F, 4), (std::pair{4, 0})) << "the Player";
}

TEST_F(DarwinAppKit, CapturedMotionKeepsThePointerWhereTheCaptureBegan) {
    appkit::RawEvent moved;
    moved.kind = appkit::EventKind::kMouseMoved;
    moved.x = 100;
    moved.y = 50;
    deliver(moved);
    moved.relative = true;
    for (int step = 1; step <= 5; ++step) {
        moved.x = 100 + step * 200;
        moved.y = 50 + step * 200;
        moved.dx = 200;
        deliver(moved);
    }
    EXPECT_EQ(call("_probe_moved_x"), 100);
    EXPECT_EQ(call("_probe_moved_y"), 250);
}

TEST_F(DarwinAppKit, ClicksPassThroughAViewWhoseHitTestDeclines) {
    ASSERT_EQ(call("_probe_add_declining_overlay"), 1);
    appkit::RawEvent down;
    down.kind = appkit::EventKind::kMouseDown;
    down.x = 100;
    down.y = 50;
    deliver(down);
    EXPECT_EQ(call("_probe_overlay_downs"), 0);
    EXPECT_EQ(call("_probe_mouse_downs"), 1);
}
TEST_F(DarwinAppKit, FullSizeContentViewsFillTheFrameInStudio) {
    nightcap::darwin::use_host_displays(true);
    const int result = call("_probe_full_size_content_view");
    nightcap::darwin::use_host_displays(false);
    EXPECT_EQ(result, 1);
}
// The Player's clicks map against the title bar strip, so its content view keeps out of it.
TEST_F(DarwinAppKit, PlayerFullSizeContentViewsKeepTheTitleBar) {
    EXPECT_EQ(call("_probe_full_size_content_view"), -3);
}
TEST_F(DarwinAppKit, PlayerIgnoresWindowSystemMaximize) {
    const int window = call("_probe_open_zoom_window");
    backend()->set_maximized(window, true);
    EXPECT_EQ(call("_probe_zoom_window_is_zoomed"), 0);
}
TEST_F(DarwinAppKit, StudioReportsWindowSystemMaximize) {
    const int window = call("_probe_open_zoom_window");
    backend()->set_maximized(window, true);
    use_host_displays(true);
    const int zoomed = call("_probe_zoom_window_is_zoomed");
    use_host_displays(false);
    EXPECT_EQ(zoomed, 1);
}
TEST_F(DarwinAppKit, ScrollersPlaceTheirKnob) { EXPECT_EQ(call("_probe_scroller_parts"), 127); }
TEST_F(DarwinAppKit, ScrollersDrawAKnobOnATrack) {
    const int alphas = call("_probe_scroller_drawing");
    EXPECT_GT(alphas / 1000, 140);
    EXPECT_NEAR(alphas % 1000, 31, 2);
}
// Qt saves the size a window has when it hears of a maximize as the size to restore.
TEST_F(DarwinAppKit, StudioHearsOfAMaximizeAtTheOldSize) {
    const int window = call("_probe_open_zoom_window");
    call("_probe_watch_zoom_window");
    use_host_displays(true);
    backend()->set_maximized(window, true);
    appkit::RawEvent resized;
    resized.kind = appkit::EventKind::kWindowResized;
    resized.window = window;
    resized.dx = 1920, resized.dy = 1052;
    backend()->inject(resized);
    call("_probe_pump");
    use_host_displays(false);
    EXPECT_EQ(call("_probe_width_at_maximize"), 200);
}
TEST_F(DarwinAppKit, StudioWindowsCoveringTheScreenRestoreSmaller) {
    use_host_displays(true);
    const int window = call("_probe_zoom_covering_window");
    use_host_displays(false);
    int x = 0, y = 0, width = 0, height = 0;
    backend()->get_frame(window, x, y, width, height);
    EXPECT_TRUE(backend()->maximized(window));
    EXPECT_EQ(width, 1440);
    EXPECT_LT(height, 850);
}
class DarwinAppKitPopups : public DarwinAppKit {
protected:
    void SetUp() override {
        DarwinAppKit::SetUp();
        use_host_displays(true);
    }
    void TearDown() override {
        call("_probe_close_popups");
        use_host_displays(false);
    }
    void send(int window, appkit::EventKind kind) {
        appkit::RawEvent event;
        event.kind = kind;
        event.window = window;
        backend()->inject(std::move(event));
        call("_probe_pump");
    }
};
TEST_F(DarwinAppKitPopups, MenusAttachToTheWindowTheyOpenOverAndLeaveItTheKeyboard) {
    const int menu = call("_probe_open_menu");
    const auto spec = backend()->opened(menu);
    ASSERT_TRUE(spec);
    EXPECT_EQ(spec->popup_of, window_);
    EXPECT_FALSE(spec->tooltip);
    EXPECT_TRUE(spec->borderless);
    EXPECT_EQ(spec->x, 20);
    EXPECT_EQ(spec->y, 20);
    EXPECT_TRUE(backend()->shown(menu));
    EXPECT_EQ(call("_probe_main_window_is_key"), 1);
    EXPECT_GE(call("_probe_popup_moves"), 1);
}
TEST_F(DarwinAppKitPopups, SubmenusAttachToTheirMenuAndTooltipsToTheWindow) {
    const int menu = call("_probe_open_menu");
    const auto submenu = backend()->opened(call("_probe_open_submenu"));
    ASSERT_TRUE(submenu);
    EXPECT_EQ(submenu->popup_of, menu);
    EXPECT_EQ(submenu->x, 100);
    EXPECT_EQ(submenu->y, 20);
    const auto tooltip = backend()->opened(call("_probe_open_tooltip"));
    ASSERT_TRUE(tooltip);
    EXPECT_EQ(tooltip->popup_of, window_);
    EXPECT_TRUE(tooltip->tooltip);
    EXPECT_EQ(call("_probe_window_under_popover"), window_);
}
TEST_F(DarwinAppKitPopups, APopoverAtTheTooltipLevelTakesClicks) {
    const int popover = call("_probe_open_popover");
    const auto spec = backend()->opened(popover);
    ASSERT_TRUE(spec);
    EXPECT_EQ(spec->popup_of, window_);
    EXPECT_FALSE(spec->tooltip);
    EXPECT_EQ(call("_probe_window_under_popover"), popover);
    EXPECT_EQ(call("_probe_main_window_is_key"), 1);
}
// Studio's menus close on a press that Qt hears of.
TEST_F(DarwinAppKitPopups, APressOnTheTitleBarReachesQtOnlyWhileAMenuIsOpen) {
    ASSERT_EQ(call("_probe_add_caption_overlay"), 1);
    const auto press = [&] {
        for (const auto kind : {appkit::EventKind::kMouseDown, appkit::EventKind::kMouseUp}) {
            appkit::RawEvent event;
            event.kind = kind;
            event.x = 10;
            event.y = 10;
            deliver(event);
        }
    };
    press();
    EXPECT_EQ(call("_probe_overlay_downs"), 1);
    call("_probe_open_tooltip");
    press();
    EXPECT_EQ(call("_probe_overlay_downs"), 2) << "a tooltip is no menu";
    EXPECT_EQ(call("_probe_qt_downs"), 0);
    call("_probe_close_popups");
    int seen = 0;
    for (const char* menu : {"_probe_open_popover", "_probe_open_menu"}) {
        call(menu);
        press();
        EXPECT_EQ(call("_probe_qt_downs"), ++seen) << menu;
        call("_probe_close_popups");
    }
    press();
    EXPECT_EQ(call("_probe_overlay_downs"), 3);
}
// Studio misses the click that closes a menu by its name now and then, and spends the next one on that.
TEST_F(DarwinAppKitPopups, AMenuNameThatStaysSilentAfterClosingIsClickedAgain) {
    ASSERT_EQ(call("_probe_add_caption_overlay"), 1);
    int presses = 0;
    const auto click = [&](double x) {
        for (const auto kind : {appkit::EventKind::kMouseDown, appkit::EventKind::kMouseUp}) {
            appkit::RawEvent event;
            event.kind = kind;
            event.x = x;
            event.y = 10;
            deliver(event);
        }
    };
    const auto heard = [&] {
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(400);
        while (std::chrono::steady_clock::now() < until) {
            call("_probe_pump");
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        const int all = call("_probe_overlay_downs") + call("_probe_qt_downs");
        return all - std::exchange(presses, all);
    };
    const auto open_and_close = [&](double name, double press) {
        click(name);
        call("_probe_open_popover");
        click(press);
        call("_probe_close_popups");
        EXPECT_EQ(heard(), 2);
    };
    open_and_close(10, 10);
    click(10);
    EXPECT_EQ(heard(), 2) << "nothing opened, so the click is repeated";
    EXPECT_EQ(heard(), 0) << "once";
    click(10);
    EXPECT_EQ(heard(), 1);

    open_and_close(10, 10);
    click(10);
    call("_probe_open_popover");
    EXPECT_EQ(heard(), 1) << "the menu opened";
    call("_probe_close_popups");

    open_and_close(10, 90);
    click(90);
    EXPECT_EQ(heard(), 1) << "another button's click is its own";
}
TEST_F(DarwinAppKitPopups, AClearLayerMakesItsPopupClearButNotAWindow) {
    call("_probe_open_popover");
    const auto layer_in = probe<void* (*)(int)>(linker_, "_probe_metal_layer");
    const auto set_opaque = probe<void (*)(void*, int)>(linker_, "_probe_metal_layer_set_opaque");
    ASSERT_TRUE(layer_in != nullptr && set_opaque != nullptr);
    for (const bool popover : {true, false}) {
        void* const layer = layer_in(popover ? 1 : 0);
        EXPECT_TRUE(ak::layer_window_opaque(static_cast<fnd::Id>(layer)));
        set_opaque(layer, 0);
        EXPECT_EQ(ak::layer_window_opaque(static_cast<fnd::Id>(layer)), !popover);
        set_opaque(layer, 1);
        EXPECT_TRUE(ak::layer_window_opaque(static_cast<fnd::Id>(layer)));
    }
}
// Qt takes pointer moves over a child it doesn't count as drawn for the parent's, and shows the parent's cursor.
TEST_F(DarwinAppKitPopups, AViewWithALayerIsToldToDisplayItOncePerRequest) {
    const auto displays = [&] {
        call("_probe_pump");
        call("_probe_pump");
        return call("_probe_layer_displays");
    };
    call("_probe_layer_view");
    EXPECT_EQ(displays(), 1);
    call("_probe_layer_mark");
    EXPECT_EQ(displays(), 2);
    call("_probe_layer_resize");
    EXPECT_EQ(displays(), 3);

    call("_probe_layer_hide_pane");
    EXPECT_EQ(call("_probe_layer_hides"), 1);
    call("_probe_layer_mark");
    EXPECT_EQ(displays(), 3);
    call("_probe_layer_show_pane");
    EXPECT_EQ(displays(), 4);
    call("_probe_layer_remove");
}
TEST_F(DarwinAppKit, PlayerViewsAreNotToldToDisplayTheirLayers) {
    call("_probe_layer_view");
    call("_probe_pump");
    call("_probe_layer_hide_pane");
    EXPECT_EQ(call("_probe_layer_displays"), 0);
    EXPECT_EQ(call("_probe_layer_hides"), 0);
    call("_probe_layer_remove");
}
TEST_F(DarwinAppKitPopups, TitleBarsTakeTheWindowsColor) {
    const auto open = probe<int (*)(int)>(linker_, "_probe_open_colored_dialog");
    EXPECT_EQ(backend()->looks(open(1)).title_bar, 0x3366ffu);
    const int window = open(0);
    EXPECT_EQ(backend()->looks(window).title_bar, 0x3366ffu);
    call("_probe_recolor_dialog");
    EXPECT_EQ(backend()->looks(window).title_bar, 0xffffffu);
    use_host_displays(false);
    EXPECT_EQ(backend()->looks(open(1)).title_bar, std::nullopt);
}
TEST_F(DarwinAppKitPopups, ATitleBarThatLosesItsColorGoesBackToTheDesktops) {
    const int window = probe<int (*)(int)>(linker_, "_probe_open_colored_dialog")(1);
    const auto after = [&](int how) {
        probe<int (*)(int)>(linker_, "_probe_change_dialog")(how);
        return backend()->looks(window).title_bar;
    };
    EXPECT_EQ(after(0), std::nullopt) << "no longer clear";
    EXPECT_EQ(after(1), 0x3366ffu);
    EXPECT_EQ(after(3), std::nullopt) << "a see-through color";
    call("_probe_recolor_dialog");
    EXPECT_EQ(after(1), 0xffffffu);
    EXPECT_EQ(after(2), std::nullopt) << "no color";
}
TEST_F(DarwinAppKitPopups, StudioKeepsItsTitleBarsColorWhenQtDropsIt) {
    const int window = probe<int (*)(int)>(linker_, "_probe_open_colored_dialog")(1);
    EXPECT_EQ(call("_probe_guard_dialog"), 2) << "told of Qt's change and of its own";
    EXPECT_EQ(backend()->looks(window).title_bar, 0x3366ffu);
    use_host_displays(false);
    EXPECT_EQ(call("_probe_guard_dialog"), 0) << "the Player's windows stay as they were";
}
TEST_F(DarwinAppKitPopups, WhatStudioLeavesClearShowsTheWindowsColor) {
    constexpr std::uint32_t kBlue = 0xff3366ffu, kWhite = 0xffffffffu, kRed = 0xffff0000u;
    const auto blend = probe<int (*)(std::uint32_t, int)>(linker_, "_probe_blend_looks");
    const auto draw = probe<int (*)(int)>(linker_, "_probe_draw_looks");
    const auto pixel = [&] {
        EXPECT_EQ(draw(1), 1);
        const std::optional<ak::FocusTarget> target = ak::focus_target();
        const std::uint32_t found = target ? target->pixels[0] : 0;
        draw(0);
        return found;
    };
    probe<int (*)(int)>(linker_, "_probe_open_colored_dialog")(1);
    call("_probe_reopen_looks");
    ASSERT_EQ(blend(kRed, 0), 1);
    EXPECT_EQ(pixel(), kRed);
    blend(0, 0);
    EXPECT_EQ(pixel(), kBlue) << "not what was drawn before";
    call("_probe_recolor_dialog");
    call("_probe_pump");
    EXPECT_EQ(pixel(), kWhite) << "before anything draws again";
    blend(kRed, 0);
    blend(0, 1);
    EXPECT_EQ(pixel(), kRed) << "a view inside shows the one it is in";
    call("_probe_clear_looks");
    call("_probe_pump");
    EXPECT_EQ(pixel(), kWhite) << "a hidden Metal layer is under a window that isn't opaque";
    blend(0, 0);
    EXPECT_EQ(pixel(), kWhite);
    blend(kRed, 0);
    use_host_displays(false);
    blend(0, 0);
    EXPECT_EQ(pixel(), kRed) << "the Player's stays as it was";
}
TEST_F(DarwinAppKitPopups, StudiosDelegatesAndTargetsAreNotKeptAlive) {
    EXPECT_EQ(call("_probe_links_let_go"), 10);
    use_host_displays(false);
    EXPECT_EQ(call("_probe_links_let_go"), 0) << "the Player's stay as they were";
}
TEST_F(DarwinAppKitPopups, OnlyAMenuThatFillsItsEdgesGetsAShadow) {
    const auto open = probe<int (*)(int)>(linker_, "_probe_open_shadowed_menu");
    const auto draw = probe<int (*)(int)>(linker_, "_probe_draw_looks");
    const auto shadow_after = [&](int window, std::uint32_t edge) {
        call("_probe_pump");
        EXPECT_EQ(draw(1), 1);
        const std::optional<ak::FocusTarget> target = ak::focus_target();
        if (target) {
            std::fill_n(target->pixels, target->width * target->height, 0xff202020u);
            target->pixels[0] = 0;
            std::fill_n(target->pixels + target->width / 4, target->width / 2, edge);
        }
        draw(0);
        call("_probe_pump");
        return backend()->looks(window).shadow;
    };
    const int clear = open(0);
    EXPECT_FALSE(shadow_after(clear, 0));
    EXPECT_TRUE(shadow_after(clear, 0xff202020u)) << "rounded corners are clear, the edges are not";
    EXPECT_FALSE(shadow_after(clear, 0x40000000u));
    const int again = call("_probe_reopen_looks");
    EXPECT_NE(again, clear);
    EXPECT_TRUE(shadow_after(again, 0xff202020u));
    const int solid = open(1);
    EXPECT_TRUE(shadow_after(solid, 0xff202020u));
    const auto fade = probe<int (*)(int)>(linker_, "_probe_fade_looks");
    fade(50);
    EXPECT_FALSE(backend()->looks(solid).shadow);
    fade(100);
    EXPECT_TRUE(backend()->looks(solid).shadow);
    use_host_displays(false);
    EXPECT_FALSE(shadow_after(open(1), 0xff202020u));
}
TEST_F(DarwinAppKitPopups, AFadeReachesTheWindowAndTheNextOneItIsShownIn) {
    const int first = probe<int (*)(int)>(linker_, "_probe_open_shadowed_menu")(1);
    const auto fade = probe<int (*)(int)>(linker_, "_probe_fade_looks");
    EXPECT_EQ(fade(25), 100);
    EXPECT_EQ(backend()->looks(first).opacity, 0.25);
    EXPECT_EQ(backend()->looks(call("_probe_reopen_looks")).opacity, 0.25);
    use_host_displays(false);
    const int players = probe<int (*)(int)>(linker_, "_probe_open_shadowed_menu")(1);
    fade(150);
    EXPECT_EQ(fade(25), 150);
    EXPECT_EQ(backend()->looks(players).opacity, 1);
}
TEST_F(DarwinAppKitPopups, AMenuShownAgainIsAFreshPopup) {
    const int first = call("_probe_open_menu");
    const int again = call("_probe_reopen_menu");
    EXPECT_FALSE(backend()->opened(first));
    const auto spec = backend()->opened(again);
    ASSERT_TRUE(spec);
    EXPECT_EQ(spec->popup_of, window_);
    EXPECT_TRUE(backend()->shown(again));
}
TEST_F(DarwinAppKitPopups, MenusCloseWithTheFocusOrWhenTheWindowSystemAsks) {
    const int menu = call("_probe_open_menu");
    const int submenu = call("_probe_open_submenu");
    send(window_, appkit::EventKind::kWindowBlur);
    EXPECT_FALSE(backend()->shown(menu));
    EXPECT_FALSE(backend()->shown(submenu));
    EXPECT_EQ(call("_probe_popup_closes"), 2);

    const int again = call("_probe_reopen_menu");
    ASSERT_TRUE(backend()->shown(again));
    send(again, appkit::EventKind::kWindowClose);
    EXPECT_FALSE(backend()->shown(again));
    EXPECT_EQ(call("_probe_popup_closes"), 3);
    EXPECT_TRUE(backend()->opened(again));
}
TEST_F(DarwinAppKitPopups, ADialogStaysAboveTheWindowInUse) {
    const auto open_dialog = probe<int (*)(int)>(linker_, "_probe_open_dialog");
    const auto end_dialog = probe<void (*)(int)>(linker_, "_probe_end_dialog");
    const int first = open_dialog(0);
    const int second = open_dialog(1);
    EXPECT_EQ(backend()->looks(first).owner, window_);
    EXPECT_EQ(backend()->looks(second).owner, first);
    send(second, appkit::EventKind::kWindowClose);
    end_dialog(1);
    EXPECT_EQ(backend()->looks(first).owner, window_);
    end_dialog(0);
    // The window system would close the dialog with it.
    send(window_, appkit::EventKind::kWindowClose);
    EXPECT_FALSE(backend()->opened(window_));
    EXPECT_TRUE(backend()->shown(first));
    EXPECT_EQ(backend()->looks(first).owner, 0);
}
TEST_F(DarwinAppKitPopups, ADialogOutlivingTheOneBelowStaysAboveTheWindow) {
    const auto open_dialog = probe<int (*)(int)>(linker_, "_probe_open_dialog");
    const auto end_dialog = probe<void (*)(int)>(linker_, "_probe_end_dialog");
    const int first = open_dialog(0);
    const int second = open_dialog(1);
    ASSERT_EQ(backend()->looks(second).owner, first);
    probe<void (*)(int)>(linker_, "_probe_hide_dialog")(0);
    EXPECT_EQ(backend()->looks(first).owner, 0);
    EXPECT_EQ(backend()->looks(second).owner, window_);
    send(second, appkit::EventKind::kWindowClose);
    end_dialog(1);
    end_dialog(0);
}
TEST_F(DarwinAppKitPopups, ASheetStaysAboveItsWindow) {
    const auto open_sheet = probe<int (*)(int)>(linker_, "_probe_open_sheet");
    const int sheet = open_sheet(1);
    EXPECT_NE(backend()->looks(sheet).owner, 0);
    EXPECT_NE(backend()->looks(sheet).owner, window_);
    open_sheet(0);
    EXPECT_EQ(backend()->looks(sheet).owner, 0);
}
TEST_F(DarwinAppKit, ThePlayersDialogsHaveNoOwner) {
    const int dialog = probe<int (*)(int)>(linker_, "_probe_open_dialog")(0);
    EXPECT_EQ(backend()->looks(dialog).owner, 0);
    probe<void (*)(int)>(linker_, "_probe_end_dialog")(0);
}
TEST_F(DarwinAppKitPopups, AWindowADialogBlocksIgnoresItsCloseButton) {
    const auto open_dialog = probe<int (*)(int)>(linker_, "_probe_open_dialog");
    const auto end_dialog = probe<void (*)(int)>(linker_, "_probe_end_dialog");
    const int first = open_dialog(0);
    const int second = open_dialog(1);
    send(window_, appkit::EventKind::kWindowClose);
    send(first, appkit::EventKind::kWindowClose);
    EXPECT_TRUE(backend()->opened(window_));
    EXPECT_TRUE(backend()->opened(first));
    send(second, appkit::EventKind::kWindowClose);
    EXPECT_FALSE(backend()->opened(second));
    end_dialog(1);
    send(first, appkit::EventKind::kWindowClose);
    EXPECT_FALSE(backend()->opened(first));
    end_dialog(0);
    send(window_, appkit::EventKind::kWindowClose);
    EXPECT_FALSE(backend()->opened(window_));
}
TEST_F(DarwinAppKitPopups, AFullScreenWindowSaysSoInItsStyle) { EXPECT_EQ(call("_probe_full_screen_style"), 1); }
TEST_F(DarwinAppKitPopups, FullScreenIsAnnouncedOnceItHappened) {
    const int window = call("_probe_watch_full_screen");
    send(window, appkit::EventKind::kWindowFullscreen);
    EXPECT_EQ(call("_probe_full_screen_notes"), 1);
    send(window, appkit::EventKind::kWindowWindowed);
    EXPECT_EQ(call("_probe_full_screen_notes"), 11);
}
TEST_F(DarwinAppKitPopups, AWindowFollowsTheScreenAndScaleItIsOn) {
    appkit::HeadlessBackend& desktop = *backend();
    const std::vector<appkit::Display> before = desktop.screens;
    desktop.screens = {{0, 0, 1920, 1080, 1, 60, "left"}, {1920, 0, 1280, 720, 1.5, 60, "right"}};
    const int window = call("_probe_watch_screen");
    EXPECT_EQ(call("_probe_window_screen_width"), 1920);

    desktop.windows_on = 1;
    send(window, appkit::EventKind::kWindowScreen);
    EXPECT_EQ(call("_probe_window_screen_width"), 1280);
    EXPECT_EQ(call("_probe_screen_notes"), 1111);
    send(window, appkit::EventKind::kWindowScreen);
    EXPECT_EQ(call("_probe_screen_notes"), 0) << "nothing changed";

    desktop.screens[1].scale = 2;
    send(window, appkit::EventKind::kWindowScreen);
    EXPECT_EQ(call("_probe_screen_notes"), 1110) << "the same screen at another scale";

    use_host_displays(false);
    EXPECT_EQ(call("_probe_window_screen_width"), 1920) << "the Player knows one screen";
    desktop.windows_on = 0;
    desktop.screens = before;
}
TEST_F(DarwinAppKitPopups, AWindowOpensOnTheScreenItWasMadeFor) {
    appkit::HeadlessBackend& desktop = *backend();
    const std::vector<appkit::Display> before = desktop.screens;
    desktop.screens = {{0, 0, 1920, 1080, 1, 60, "main"}, {200, -1000, 1280, 1000, 1, 60, "above"}};
    ak::screen_displays(true);
    const auto open = probe<int (*)(int)>(linker_, "_probe_open_on_screen");
    ASSERT_NE(open, nullptr);
    const auto place = [&](int screen) {
        int x = 0, y = 0, width = 0, height = 0;
        desktop.get_frame(open(screen), x, y, width, height);
        return std::pair{x, y};
    };
    EXPECT_EQ(place(0), (std::pair{100, 730}));
    EXPECT_EQ(place(1), (std::pair{300, -350}));
    EXPECT_EQ(place(-1), (std::pair{100, 730})) << "no screen: the main one's corner";
    use_host_displays(false);
    EXPECT_EQ(place(1), (std::pair{100, 730})) << "the Player knows one screen";
    desktop.screens = before;
    ak::screen_displays(true);
}
TEST_F(DarwinAppKitPopups, AWindowsSizeLimitsReachTheWindowSystem) {
    const auto open = probe<int (*)(int)>(linker_, "_probe_open_limited_window");
    EXPECT_EQ(backend()->looks(open(1)).limits, (appkit::SizeLimits{80, 60, 80, 60}));
    EXPECT_EQ(backend()->looks(open(0)).limits, (appkit::SizeLimits{80, 60, 0, 0}));
    use_host_displays(false);
    EXPECT_EQ(backend()->looks(open(1)).limits, appkit::SizeLimits{});
}
TEST_F(DarwinAppKitPopups, MenusOutliveTheWindowTheyOpenedOver) {
    const int menu = call("_probe_open_menu");
    call("_probe_close_main_window");
    EXPECT_FALSE(backend()->opened(menu));
    const auto spec = backend()->opened(call("_probe_menu_number"));
    ASSERT_TRUE(spec);
    EXPECT_EQ(spec->popup_of, 0);
}
TEST_F(DarwinAppKitPopups, FramelessToolWindowsOpenInPlaceAndTakeTheKeyboard) {
    const int panel = call("_probe_open_tool_panel");
    const auto spec = backend()->opened(panel);
    ASSERT_TRUE(spec);
    EXPECT_EQ(spec->popup_of, window_);
    EXPECT_EQ(spec->x, 20);
    EXPECT_EQ(spec->y, 20);
    EXPECT_EQ(call("_probe_tool_panel_is_key"), 1);
    EXPECT_EQ(call("_probe_main_window_is_key"), 0);
    // The window system still sends keys to the main window.
    send(window_, appkit::EventKind::kKeyDown);
    EXPECT_EQ(call("_probe_tool_panel_keys"), 1);

    call("_probe_hide_tool_panel");
    EXPECT_EQ(call("_probe_main_window_is_key"), 1);
    send(window_, appkit::EventKind::kKeyDown);
    EXPECT_EQ(call("_probe_tool_panel_keys"), 1);
}
TEST_F(DarwinAppKitPopups, FloatingPanelsArePartOfTheirWindow) {
    EXPECT_FALSE(backend()->opened(call("_probe_open_menu"))->panel);
    const int panel = call("_probe_open_floating_panel");
    const auto spec = backend()->opened(panel);
    ASSERT_TRUE(spec);
    EXPECT_TRUE(spec->panel);
    EXPECT_EQ(spec->popup_of, window_);
}
TEST_F(DarwinAppKitPopups, FloatingPanelsResizeByTheirEdges) {
    using enum appkit::EventKind;
    const int panel = call("_probe_open_floating_panel");
    const auto side = probe<int (*)(int)>(linker_, "_probe_panel_frame");
    const auto frame = [&] { return std::array{side(0), side(1), side(2), side(3)}; };
    const auto [left, bottom, width, height] = frame();
    int x = 0, y = 0, across = 0, down = 0, owner_y = 0;
    backend()->get_frame(window_, x, owner_y, across, down);
    backend()->get_frame(panel, x, y, across, down);
    const auto point = [&, screen = owner_y + y + down + bottom](appkit::EventKind kind, int at_x, int at_y) {
        backend()->move_mouse(at_x, screen - at_y);
        send(panel, kind);
    };
    point(kMouseMoved, left + width / 2, bottom + 1);
    EXPECT_EQ(backend()->cursor_shape(), 6);
    point(kMouseMoved, left + width - 2, bottom + 2);
    EXPECT_EQ(backend()->cursor_shape(), 8);
    point(kMouseDown, left + width - 2, bottom + 2);
    point(kMouseDragged, left + width + 28, bottom - 18);
    EXPECT_EQ(frame(), (std::array{left, bottom - 20, width + 30, height + 20}));
    point(kMouseDragged, left - 200, bottom + 400);
    EXPECT_EQ(side(0), left);
    EXPECT_EQ(side(1) + side(3), bottom + height) << "the top edge stays";
    EXPECT_EQ(side(2), 90);
    EXPECT_EQ(side(3), 70);
    point(kMouseUp, left, bottom);
    const auto after = frame();
    point(kMouseDragged, left + 300, bottom);
    EXPECT_EQ(frame(), after);
}
TEST_F(DarwinAppKitPopups, AToolWindowTakesTextInputThroughTheWindowThatHasTheKeyboard) {
    const auto takes_text = probe<int (*)(int)>(linker_, "_probe_qt_input_takes_text");
    ASSERT_NE(takes_text, nullptr);
    use_host_displays(true);
    call("_probe_open_tool_panel");
    call("_probe_qt_input_focus_in_panel");
    takes_text(1);
    call("_probe_pump");
    const appkit::HeadlessBackend::TextInputState state = backend()->text_input();
    use_host_displays(false);
    EXPECT_TRUE(state.active);
    EXPECT_EQ(state.window, window_);
    EXPECT_DOUBLE_EQ(state.caret.x, 150);
    EXPECT_DOUBLE_EQ(state.caret.y, 34);
}
TEST_F(DarwinAppKitPopups, ToolWindowsLoseTheKeyboardToAClickOutsideOrAnotherApp) {
    const int panel = call("_probe_open_tool_panel");
    send(panel, appkit::EventKind::kMouseDown);
    EXPECT_EQ(call("_probe_tool_panel_is_key"), 1);
    send(window_, appkit::EventKind::kMouseDown);
    EXPECT_EQ(call("_probe_tool_panel_is_key"), 0);
    EXPECT_EQ(call("_probe_main_window_is_key"), 1);

    send(panel, appkit::EventKind::kMouseDown);
    EXPECT_EQ(call("_probe_tool_panel_is_key"), 1);
    send(window_, appkit::EventKind::kWindowBlur);
    EXPECT_EQ(call("_probe_tool_panel_is_key"), 0);
    EXPECT_EQ(call("_probe_main_window_is_key"), 0);
    // Closing is up to the client.
    EXPECT_TRUE(backend()->shown(panel));
    EXPECT_EQ(call("_probe_popup_closes"), 0);
}
TEST_F(DarwinAppKitPopups, AFloatingDockPanelFollowsThePointerUntilTheButtonIsReleased) {
    const int panel = call("_probe_open_floating_panel");
    const auto spec = backend()->opened(panel);
    ASSERT_TRUE(spec);
    EXPECT_EQ(spec->popup_of, window_);
    EXPECT_EQ(call("_probe_tool_panel_is_key"), 1);
    int x = 0, y = 0, width = 0, height = 0;
    backend()->get_frame(panel, x, y, width, height);
    const auto expect_moved = [&](int dx, int dy) {
        int now_x = 0, now_y = 0, now_width = 0, now_height = 0;
        backend()->get_frame(panel, now_x, now_y, now_width, now_height);
        EXPECT_EQ(now_x - x, dx);
        EXPECT_EQ(now_y - y, dy);
        EXPECT_EQ(now_width, width);
        EXPECT_EQ(now_height, height);
    };

    // The press was on the docked panel, so its window gets the whole drag.
    backend()->move_mouse(100, 800);
    send(window_, appkit::EventKind::kMouseDown);
    EXPECT_EQ(call("_probe_event_to_cg"), 1);
    EXPECT_EQ(call("_probe_drag_floating_panel"), 1);
    const int moves = call("_probe_popup_moves");
    backend()->move_mouse(130, 790);
    send(window_, appkit::EventKind::kMouseDragged);
    expect_moved(30, -10);
    EXPECT_GT(call("_probe_popup_moves"), moves);

    send(window_, appkit::EventKind::kMouseUp);
    backend()->move_mouse(300, 300);
    send(window_, appkit::EventKind::kMouseDragged);
    expect_moved(30, -10);
}
TEST_F(DarwinAppKitPopups, LeavingAMenuEntersTheWindowWhereThePointerIs) {
    call("_probe_track");
    const int menu = call("_probe_open_menu");
    send(menu, appkit::EventKind::kMouseEntered);
    appkit::RawEvent moved;
    moved.kind = appkit::EventKind::kMouseMoved;
    moved.window = menu;
    moved.x = 30, moved.y = 5;
    backend()->inject(moved);
    call("_probe_pump");

    backend()->move_mouse(call("_probe_content_left") + 120, call("_probe_content_top") + 60);
    send(menu, appkit::EventKind::kMouseExited);
    send(window_, appkit::EventKind::kMouseEntered);
    const int crossings = call("_probe_crossings");
    call("_probe_untrack");
    EXPECT_EQ(crossings, 10);
    EXPECT_EQ(call("_probe_entered_x"), 120);
    EXPECT_EQ(call("_probe_entered_y"), call("_probe_content_height") - 60);
}
TEST_F(DarwinAppKit, PlayerWindowsNeverOpenAsPopups) {
    const auto spec = backend()->opened(call("_probe_open_menu"));
    call("_probe_close_popups");
    ASSERT_TRUE(spec);
    EXPECT_EQ(spec->popup_of, 0);
    EXPECT_FALSE(spec->borderless);
    EXPECT_FALSE(spec->scratch);
}
TEST_F(DarwinAppKit, FlippedViewsCountFromTheTop) { EXPECT_EQ(call("_probe_flipped_conversion"), 1); }
TEST_F(DarwinAppKit, BuildsAMouseEventForAWindowDrag) { EXPECT_EQ(call("_probe_built_mouse_event"), 1); }
TEST_F(DarwinAppKit, MenusKeepTheirItemTreeForSubclassedItems) { EXPECT_EQ(call("_probe_menu_tree"), 0x1f); }
TEST_F(DarwinAppKit, WindowsOpenThroughTheScreenInitializer) { EXPECT_EQ(call("_probe_window_on_screen"), 1); }
TEST_F(DarwinAppKit, ApplicationDefinedEventsKeepTheirSubtypeAndData) {
    EXPECT_EQ(call("_probe_application_defined_event"), 1);
}

TEST_F(DarwinAppKit, PointerCrossingsReachTrackingAreaOwners) {
    call("_probe_track");
    appkit::RawEvent crossing;
    crossing.kind = appkit::EventKind::kMouseEntered;
    deliver(crossing);
    EXPECT_EQ(call("_probe_crossings"), 10);
    crossing.kind = appkit::EventKind::kMouseExited;
    deliver(crossing);
    EXPECT_EQ(call("_probe_crossings"), 11);
    call("_probe_untrack");
    crossing.kind = appkit::EventKind::kMouseEntered;
    deliver(crossing);
    EXPECT_EQ(call("_probe_crossings"), 11);
}

TEST_F(DarwinAppKit, AViewsCursorRectSetsTheCursor) { EXPECT_EQ(call("_probe_cursor_rect"), 1); }

// Qt's views leave -mouseMoved: off themselves and take moves at their tracking area's owner.
TEST_F(DarwinAppKit, MovesReachTheOwnerOfATrackingAreaThatAsksForThem) {
    call("_probe_track_moves");
    appkit::RawEvent moved;
    moved.kind = appkit::EventKind::kMouseMoved;
    moved.x = 100;
    moved.y = 50;
    deliver(moved);
    EXPECT_EQ(call("_probe_tracker_moves"), 1);
    EXPECT_EQ(call("_probe_view_moves"), 1);
}

TEST_F(DarwinAppKit, AStudioViewWithoutACursorDoesNotKeepItsNeighbours) {
    const auto shape_at = [this](double x) {
        appkit::RawEvent moved;
        moved.kind = appkit::EventKind::kMouseMoved;
        moved.x = x;
        moved.y = 50;
        deliver(moved);
        return backend()->cursor_shape();
    };
    use_host_displays(true);
    call("_probe_splitter_add");
    EXPECT_EQ(shape_at(102), 5);
    EXPECT_EQ(shape_at(105), 0);
    EXPECT_EQ(shape_at(102), 5);
    use_host_displays(false);
}

TEST_F(DarwinAppKit, AStudioViewWithoutACursorAreaTakesTheCursorOfTheViewAroundIt) {
    const auto shape_at = [this](double x) {
        appkit::RawEvent moved;
        moved.kind = appkit::EventKind::kMouseMoved;
        moved.x = x;
        moved.y = 50;
        deliver(moved);
        return backend()->cursor_shape();
    };
    use_host_displays(true);
    call("_probe_splitter_add");
    call("_probe_cursor_holder_add");
    ASSERT_EQ(shape_at(110), 0);
    EXPECT_EQ(shape_at(60), 0);
    EXPECT_EQ(shape_at(20), 5);
    EXPECT_EQ(shape_at(110), 0);
    EXPECT_EQ(shape_at(20), 5);
    use_host_displays(false);
}

TEST_F(DarwinAppKit, AnAreaRemovedDuringAMoveGetsNoMove) {
    call("_probe_track_removed");
    appkit::RawEvent moved;
    moved.kind = appkit::EventKind::kMouseMoved;
    moved.x = 100;
    moved.y = 50;
    deliver(moved);
    EXPECT_EQ(call("_probe_tracker_moves"), 0);
}

TEST_F(DarwinAppKit, ResizeCursorsReachTheBackendAsResizeCursors) {
    call("_probe_cursor_left_right");
    EXPECT_EQ(backend()->cursor_shape(), 5);
    call("_probe_cursor_up_down");
    EXPECT_EQ(backend()->cursor_shape(), 6);
}

TEST_F(DarwinAppKit, OnlyStudioFollowsTheDesktopsDoubleClickTime) {
    static int asked = 0;
    appkit::read_double_click_time_with([]() -> std::optional<int> { return ++asked, 650; });
    EXPECT_EQ(call("_probe_double_click_ms"), 500);
    EXPECT_EQ(asked, 0);
    use_host_displays(true);
    EXPECT_EQ(call("_probe_double_click_ms"), 650);
    EXPECT_EQ(call("_probe_double_click_ms"), 650);
    EXPECT_EQ(asked, 1);
    appkit::read_double_click_time_with([]() -> std::optional<int> { return std::nullopt; });
    EXPECT_EQ(call("_probe_double_click_ms"), 500);
    appkit::read_double_click_time_with(nullptr);
    use_host_displays(false);
}

TEST_F(DarwinAppKit, OnlyStudioTellsTheHandCursorsFromTheMoveArrow) {
    use_host_displays(true);
    call("_probe_cursor_open_hand");
    EXPECT_EQ(backend()->cursor_shape(), 11);
    call("_probe_cursor_closed_hand");
    EXPECT_EQ(backend()->cursor_shape(), 12);
    use_host_displays(false);
    call("_probe_cursor_open_hand");
    EXPECT_EQ(backend()->cursor_shape(), 10);
    call("_probe_cursor_closed_hand");
    EXPECT_EQ(backend()->cursor_shape(), 10);
}

TEST_F(DarwinAppKit, ACursorMadeFromACGImageKeepsItsPicture) {
    call("_probe_cursor_from_cg_image");
    EXPECT_EQ(backend()->cursor_shape(), 3);
    EXPECT_EQ(backend()->cursor_picture().width, 4);
    EXPECT_EQ(backend()->cursor_picture().hot_y, 2);
}

TEST_F(DarwinAppKit, ACursorMadeForATwoXScreenShowsAtItsSizeInPoints) {
    call("_probe_cursor_at_two_x");
    const appkit::HeadlessBackend::CursorPicture& shown = backend()->cursor_picture();
    EXPECT_EQ(shown.width, 2);
    EXPECT_EQ(shown.height, 2);
    EXPECT_EQ(shown.hot_x, 1);
    EXPECT_EQ(shown.hot_y, 1);
    EXPECT_EQ(shown.rgba, (std::vector<unsigned char>{0, 0, 0, 0, 255, 0, 0, 255, 0, 0, 0, 0, 255, 0, 0, 255}));
}

TEST_F(DarwinAppKit, ViewsUpdateTheirTrackingAreasWhenPlacedAndResized) {
    const int placed = call("_probe_tracking_updates");
    EXPECT_GE(placed, 1);
    appkit::RawEvent resize;
    resize.kind = appkit::EventKind::kWindowResized;
    resize.dx = 500;
    resize.dy = 400;
    deliver(resize);
    EXPECT_GT(call("_probe_tracking_updates"), placed);
}

// The client remakes its render targets only when its view's size changes.
TEST_F(DarwinAppKit, ARefitShowsTheContentOnePixelShorterThenItsSize) {
    backend()->set_frame(window_, 50, 730, 400, 300);
    appkit::RawEvent resize;
    resize.kind = appkit::EventKind::kWindowResized;
    resize.dx = 400;
    resize.dy = 300;
    deliver(resize);
    ASSERT_EQ(call("_probe_content_height"), 300);
    appkit::refit_windows();
    call("_probe_pump");
    EXPECT_EQ(call("_probe_content_height"), 299);
    EXPECT_EQ(call("_probe_content_width"), 400);
    for (int pump = 1; pump < appkit::kRefitPumps; ++pump) {
        call("_probe_pump");
        ASSERT_EQ(call("_probe_content_height"), 299) << pump;
    }
    call("_probe_pump");
    EXPECT_EQ(call("_probe_content_height"), 300);
    call("_probe_pump");
    EXPECT_EQ(call("_probe_content_height"), 300);
}

TEST_F(DarwinAppKit, FractionalMotionAddsUpToWholePoints) {
    const int before = call("_probe_moved_dx");
    appkit::RawEvent moved;
    moved.kind = appkit::EventKind::kMouseMoved;
    moved.relative = true;
    moved.dx = 0.25;
    for (int step = 0; step < 12; ++step) deliver(moved);
    moved.dx = -0.25;
    for (int step = 0; step < 4; ++step) deliver(moved);
    EXPECT_EQ(call("_probe_moved_dx") - before, 2);
}

// SDL on Wayland moves a window to 0,0 on fullscreen, and back on leaving it, without a move event.
TEST_F(DarwinAppKit, FullscreenChangesFollowTheBackendWindowPosition) {
    EXPECT_EQ(call("_probe_content_left"), 50);
    EXPECT_EQ(call("_probe_content_top"), 730);
    backend()->set_frame(window_, 0, 0, 1920, 1080);
    appkit::RawEvent change;
    change.kind = appkit::EventKind::kWindowFullscreen;
    deliver(change);
    change.kind = appkit::EventKind::kWindowResized;
    change.dx = 1920;
    change.dy = 1080;
    deliver(change);
    EXPECT_EQ(call("_probe_content_left"), 0);
    EXPECT_EQ(call("_probe_content_top"), 0);
    backend()->set_frame(window_, 50, 730, 400, 300);
    change.kind = appkit::EventKind::kWindowWindowed;
    deliver(change);
    change.kind = appkit::EventKind::kWindowResized;
    change.dx = 400;
    change.dy = 300;
    deliver(change);
    EXPECT_EQ(call("_probe_content_left"), 50);
    EXPECT_EQ(call("_probe_content_top"), 730);
}

TEST_F(DarwinAppKit, ResizeUpdatesTheContentViewAndTellsTheDelegate) {
    appkit::RawEvent resize;
    resize.kind = appkit::EventKind::kWindowResized;
    resize.dx = 500;
    resize.dy = 400;
    deliver(resize);
    EXPECT_EQ(call("_probe_content_width"), 500);
    EXPECT_EQ(call("_probe_content_height"), 400);
    EXPECT_EQ(call("_probe_resizes"), 1);
}

// RobloxPlayer sizes its drawable from its game view, a subview of the content view.
TEST_F(DarwinAppKit, ResizeAppliesTheSubviewsAutoresizingMasks) {
    call("_probe_add_subviews");
    appkit::RawEvent resize;
    resize.kind = appkit::EventKind::kWindowResized;
    resize.dx = 500;
    resize.dy = 400;
    deliver(resize);
    EXPECT_EQ(call("_probe_fill_size"), 500 * 1000 + 400);
    EXPECT_EQ(call("_probe_corner_origin"), 400 * 1000 + 350);
}

TEST_F(DarwinAppKit, MainScreenReportsTheBackendDisplay) { EXPECT_EQ(call("_probe_screen_width"), 1920); }

TEST_F(DarwinAppKit, AMouseLockWarpedToTheWindowCentreIsACentreLock) {
    struct CgPoint {
        double x, y;
    };
    const loader::HostLibrary coregraphics = make_coregraphics();
    const auto associate =
        reinterpret_cast<int (*)(bool)>(*coregraphics.find("_CGAssociateMouseAndMouseCursorPosition"));
    const auto warp = reinterpret_cast<int (*)(CgPoint)>(*coregraphics.find("_CGWarpMouseCursorPosition"));
    const CgPoint centre{50 + 400 / 2.0, 1080 - (50 + 300 / 2.0)};

    associate(false);
    EXPECT_FALSE(mouse_lock_centered());
    warp(centre);
    EXPECT_TRUE(mouse_lock_centered());
    warp(CgPoint{120, 700});
    EXPECT_FALSE(mouse_lock_centered());
    warp(centre);
    associate(true);
    EXPECT_FALSE(mouse_lock_centered());
}

TEST_F(DarwinAppKit, TheFirstMotionAfterACentreLockCarriesTheWarp) {
    struct CgPoint {
        double x, y;
    };
    const loader::HostLibrary coregraphics = make_coregraphics();
    const auto associate =
        reinterpret_cast<int (*)(bool)>(*coregraphics.find("_CGAssociateMouseAndMouseCursorPosition"));
    const auto warp = reinterpret_cast<int (*)(CgPoint)>(*coregraphics.find("_CGWarpMouseCursorPosition"));
    const CgPoint centre{50 + 400 / 2.0, 1080 - (50 + 300 / 2.0)};
    appkit::RawEvent moved;
    moved.kind = appkit::EventKind::kMouseMoved;
    moved.relative = true;
    moved.dx = 1;

    associate(false);
    warp(centre);
    int before = call("_probe_moved_dx");
    deliver(moved);
    EXPECT_EQ(call("_probe_moved_dx") - before, 1 + static_cast<int>(centre.x));
    before = call("_probe_moved_dx");
    warp(centre);
    deliver(moved);
    EXPECT_EQ(call("_probe_moved_dx") - before, 1);
    associate(true);
}

// Studio reads the pointer, warps it, then disconnects it, and takes the warp off the first motion.
TEST_F(DarwinAppKit, AWarpJustBeforeStudiosLockIsInTheFirstMotion) {
    struct CgPoint {
        double x, y;
    };
    const loader::HostLibrary coregraphics = make_coregraphics();
    const auto associate =
        reinterpret_cast<int (*)(bool)>(*coregraphics.find("_CGAssociateMouseAndMouseCursorPosition"));
    const auto warp = reinterpret_cast<int (*)(CgPoint)>(*coregraphics.find("_CGWarpMouseCursorPosition"));
    const auto create = reinterpret_cast<void* (*)(void*)>(*coregraphics.find("_CGEventCreate"));
    const auto location = reinterpret_cast<CgPoint (*)(void*)>(*coregraphics.find("_CGEventGetLocation"));
    appkit::RawEvent moved;
    moved.kind = appkit::EventKind::kMouseMoved;
    moved.dx = 1;

    use_host_displays(true);
    backend()->move_mouse(120, 90);
    const CgPoint from = location(create(nullptr));
    EXPECT_EQ(from.x, 120);
    EXPECT_EQ(from.y, 90);
    warp(CgPoint{150, 90});
    associate(false);
    int before = call("_probe_moved_dx");
    deliver(moved);
    EXPECT_EQ(call("_probe_moved_dx") - before, 31);
    before = call("_probe_moved_dx");
    deliver(moved);
    EXPECT_EQ(call("_probe_moved_dx") - before, 1);
    associate(true);

    // A warp with no lock after it moves nothing here, so no motion carries it.
    warp(CgPoint{300, 90});
    before = call("_probe_moved_dx");
    deliver(moved);
    EXPECT_EQ(call("_probe_moved_dx") - before, 1);
    use_host_displays(false);
}

TEST_F(DarwinAppKit, AQuitRequestedFromAnotherThreadAsksTheAppOnItsMainThread) {
    ASSERT_EQ(call("_probe_quit_setup"), 1);
    std::thread([] { request_app_quit(); }).join();
    EXPECT_EQ(call("_probe_asked_to_terminate"), 0);
    call("_probe_pump");
    EXPECT_EQ(call("_probe_asked_to_terminate"), 1);
}

TEST_F(DarwinAppKit, ClosingAWindowWhileAnotherStaysOpenDoesNotQuit) {
    ASSERT_EQ(call("_probe_close_a_second_window"), 1);
    call("_probe_pump");
    EXPECT_EQ(call("_probe_asked_after_last_window"), 0);
    EXPECT_EQ(call("_probe_asked_to_terminate"), 0);
}

TEST_F(DarwinAppKit, ClosingTheLastWindowQuitsWhenTheDelegateAsks) {
    ASSERT_GE(call("_probe_close_every_window"), 1);
    call("_probe_pump");
    EXPECT_EQ(call("_probe_asked_after_last_window"), 1);
    EXPECT_EQ(call("_probe_asked_to_terminate"), 1);
    call("_probe_pump");
    EXPECT_EQ(call("_probe_asked_to_terminate"), 1) << "asked once per close";
}

TEST(DarwinAppKitSdl, WindowGlContextAndEventsOnARealDisplay) {
    if (std::getenv("NIGHTCAP_SDL_TEST") == nullptr) GTEST_SKIP() << "set NIGHTCAP_SDL_TEST=1 to open a real window";
    appkit::Backend* const backend = testing::SdlTestBackend();
    if (backend == nullptr) GTEST_SKIP() << "no SDL3 backend";
    const auto displays = backend->displays();
    ASSERT_FALSE(displays.empty());
    EXPECT_GT(displays.front().width, 0);
    appkit::WindowSpec spec;
    spec.title = "nightcap sdl test";
    spec.surface = appkit::Surface::kOpenGl;
    const int window = backend->create_window(spec);
    ASSERT_NE(window, 0);
    backend->show(window, true);
    const int context = backend->create_gl_context(window, 3, 2);
    EXPECT_NE(context, 0);
    if (context != 0) {
        backend->make_current(context, window);
        backend->set_swap_interval(1);
        backend->swap(window);
        EXPECT_NE(backend->gl_proc("glGetString"), nullptr);
        backend->destroy_gl_context(context);
    }
    std::vector<appkit::RawEvent> events;
    backend->wake();
    backend->poll(200, events);
    backend->set_clipboard("nightcap");
    EXPECT_EQ(backend->clipboard(), "nightcap");
    backend->destroy_window(window);
}

#ifdef NIGHTCAP_HAVE_METAL
TEST(DarwinAppKitSdl, PopupsOpenWhereAskedOnARealDisplay) {
    if (std::getenv("NIGHTCAP_SDL_TEST") == nullptr) GTEST_SKIP() << "set NIGHTCAP_SDL_TEST=1 to open a real window";
    appkit::Backend* const backend = testing::SdlTestBackend();
    if (backend == nullptr) GTEST_SKIP() << "no SDL3 backend";
    if (std::string(SDL_GetCurrentVideoDriver()) != "wayland") GTEST_SKIP() << "checks Wayland's popups";
    appkit::WindowSpec spec;
    spec.surface = appkit::Surface::kVulkan;
    spec.scratch = true;
    const int window = backend->create_window(spec);
    ASSERT_NE(window, 0);
    std::vector<appkit::RawEvent> events;
    const auto wait = [&] {
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(150);
        while (std::chrono::steady_clock::now() < until) backend->poll(10, events);
    };
    // As Studio's widgets draw.
    const auto draw = [&](int target, int width, int height) {
        backend->show(target, true);
        const auto across = static_cast<std::size_t>(width);
        const std::vector<std::uint32_t> pixels(across * static_cast<std::size_t>(height), 0xFF336699);
        graphics::Damage all;
        all.Add({0, 0, width, height});
        EXPECT_EQ(
            mtl::present_window_pixels(target, pixels.data(), width, height, across * sizeof(std::uint32_t), all, true),
            graphics::PaintResult::kShown);
        wait();
    };
    const auto on_screen = [&](int popup) {
        const SDL_PropertiesID properties =
            SDL_GetWindowProperties(static_cast<SDL_Window*>(backend->vulkan_window(popup)));
        return SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WAYLAND_XDG_POPUP_POINTER, nullptr) != nullptr;
    };
    const auto open = [&](int owner, int x, int y, bool tooltip) {
        spec.popup_of = owner;
        spec.x = x, spec.y = y, spec.width = 120, spec.height = 90;
        spec.tooltip = tooltip;
        const int popup = backend->create_window(spec);
        EXPECT_NE(popup, 0);
        draw(popup, 120, 90);
        EXPECT_TRUE(on_screen(popup));
        int at_x = 0, at_y = 0, width = 0, height = 0;
        backend->get_frame(popup, at_x, at_y, width, height);
        EXPECT_EQ(at_x, x);
        EXPECT_EQ(at_y, y);
        EXPECT_EQ(width, 120);
        EXPECT_EQ(height, 90);
        return popup;
    };
    draw(window, spec.width, spec.height);
    for (int round = 0; round < 2; ++round) {
        const int menu = open(window, 40, 30, false);
        const int submenu = open(menu, 118, 10, false);
        const int tooltip = open(window, 200, 200, true);
        backend->show(menu, false);
        wait();
        EXPECT_FALSE(on_screen(submenu));
        for (const int popup : {menu, submenu, tooltip}) backend->destroy_window(popup);
        wait();
    }
    for (const appkit::RawEvent& event : events) EXPECT_NE(event.kind, appkit::EventKind::kWindowClose);
    backend->destroy_window(window);
}
#endif

class DarwinAppKitTextInput : public DarwinAppKit {
protected:
    void SetUp() override {
        DarwinAppKit::SetUp();
        ASSERT_EQ(call("_probe_editor_setup"), 1);
    }

    int at(int index) {
        const auto fn = probe<int (*)(int)>(linker_, "_probe_editor_char");
        return fn != nullptr ? fn(index) : -1;
    }

    void editing(const char* text, int start, int length = -1) {
        appkit::RawEvent event;
        event.kind = appkit::EventKind::kTextEditing;
        event.text = text;
        event.selection_start = start;
        event.selection_length = length;
        deliver(std::move(event));
    }

    void commit(const char* text) {
        appkit::RawEvent event;
        event.kind = appkit::EventKind::kTextInput;
        event.text = text;
        deliver(std::move(event));
    }

    void key(std::uint32_t code, const char* text, const char* unmodified = "") {
        appkit::RawEvent event;
        event.kind = appkit::EventKind::kKeyDown;
        event.key = code;
        event.text = text;
        event.unmodified_text = unmodified;
        deliver(std::move(event));
    }
};

TEST_F(DarwinAppKitTextInput, TheEditorStartsTextInputAtItsFrameAndStopsWhenItResigns) {
    appkit::HeadlessBackend::TextInputState state = backend()->text_input();
    ASSERT_TRUE(state.active);
    EXPECT_EQ(state.window, window_);
    EXPECT_DOUBLE_EQ(state.caret.x, 0);
    EXPECT_DOUBLE_EQ(state.caret.y, 280);
    EXPECT_DOUBLE_EQ(state.caret.width, 100);
    EXPECT_DOUBLE_EQ(state.caret.height, 20);
    const int stops = state.stops;
    call("_probe_editor_resign");
    EXPECT_FALSE(backend()->text_input().active);
    EXPECT_EQ(backend()->text_input().stops, stops + 1);
    call("_probe_editor_focus");
    EXPECT_TRUE(backend()->text_input().active);
}

TEST_F(DarwinAppKitTextInput, WindowFocusStopsAndRestartsTextInput) {
    const int starts = backend()->text_input().starts;
    appkit::RawEvent blur;
    blur.kind = appkit::EventKind::kWindowBlur;
    deliver(blur);
    EXPECT_FALSE(backend()->text_input().active);
    appkit::RawEvent focus;
    focus.kind = appkit::EventKind::kWindowFocus;
    deliver(focus);
    EXPECT_TRUE(backend()->text_input().active);
    EXPECT_EQ(backend()->text_input().starts, starts + 1);
}

TEST_F(DarwinAppKitTextInput, AReadOnlyTextViewTakesNoTextInput) {
    call("_probe_editor_read_only");
    EXPECT_FALSE(backend()->text_input().active);
}

TEST_F(DarwinAppKitTextInput, AGameViewTakesTextInputOnlyWhileATextBoxIsFocused) {
    ASSERT_EQ(call("_probe_game_editor_focus"), 1);
    EXPECT_FALSE(backend()->text_input().active) << "playing, no TextBox";
    call("_probe_game_editor_open_textbox");
    call("_probe_pump");
    EXPECT_TRUE(backend()->text_input().active);
    call("_probe_game_editor_close_textbox");
    call("_probe_pump");
    EXPECT_FALSE(backend()->text_input().active);
}

// Moving between Qt's widgets leaves the same view first responder.
TEST_F(DarwinAppKitTextInput, StudioTakesTextInputWhileAWidgetThatTakesTextHasFocus) {
    const auto takes_text = probe<int (*)(int)>(linker_, "_probe_qt_input_takes_text");
    ASSERT_NE(takes_text, nullptr);
    use_host_displays(true);
    call("_probe_qt_input_focus");
    call("_probe_pump");
    const bool in_the_3d_view = backend()->text_input().active;
    const int has_context = takes_text(1);
    call("_probe_pump");
    const bool in_a_text_box = backend()->text_input().active;
    const int stops = backend()->text_input().stops;
    editing("\xe3\x81\x8b", 1);
    const int clicked = call("_probe_qt_input_click");
    const int marked = call("_probe_qt_input_marked");
    const int clicked_again = call("_probe_qt_input_click");
    const int restarts = backend()->text_input().stops - stops;
    const bool after_the_click = backend()->text_input().active;
    takes_text(0);
    call("_probe_pump");
    const bool back_in_the_3d_view = backend()->text_input().active;
    use_host_displays(false);
    EXPECT_FALSE(in_the_3d_view);
    EXPECT_EQ(has_context, 1);
    EXPECT_TRUE(in_a_text_box);
    EXPECT_EQ(clicked, 1);
    EXPECT_EQ(marked, 11) << "one character composed, then kept";
    EXPECT_EQ(clicked_again, 0) << "nothing left to compose";
    EXPECT_EQ(restarts, 1);
    EXPECT_TRUE(after_the_click);
    EXPECT_FALSE(back_in_the_3d_view);
}

TEST_F(DarwinAppKitTextInput, AClickKeepsStudiosHalfComposedTextAfterTheWindowLostFocus) {
    const auto takes_text = probe<int (*)(int)>(linker_, "_probe_qt_input_takes_text");
    ASSERT_NE(takes_text, nullptr);
    use_host_displays(true);
    call("_probe_qt_input_focus");
    takes_text(1);
    call("_probe_pump");
    editing("\xe3\x81\x8b", 1);
    appkit::RawEvent event;
    event.kind = appkit::EventKind::kWindowBlur;
    deliver(event);
    call("_probe_pump");
    event.kind = appkit::EventKind::kWindowFocus;
    deliver(event);
    const int clicked = call("_probe_qt_input_click");
    const int marked = call("_probe_qt_input_marked");
    use_host_displays(false);
    EXPECT_EQ(clicked, 1);
    EXPECT_EQ(marked, 11) << "one character composed, then kept";
}

TEST_F(DarwinAppKitTextInput, ADeadKeyComposesIntoOneCharacter) {
    editing("\xc2\xb4", 1);
    EXPECT_EQ(call("_probe_editor_length"), 1);
    EXPECT_EQ(at(0), 0xb4);
    EXPECT_EQ(call("_probe_editor_marked_length"), 1);
    EXPECT_EQ(call("_probe_editor_selection"), 100);
    commit("\xc3\xa9");
    editing("", -1);
    EXPECT_EQ(call("_probe_editor_length"), 1);
    EXPECT_EQ(at(0), 0xe9);
    EXPECT_EQ(call("_probe_editor_marked_length"), -1);
    EXPECT_EQ(call("_probe_editor_selection"), 100);
}

TEST_F(DarwinAppKitTextInput, AnInputMethodCommitsSeveralCharactersAtOnce) {
    commit("a");
    editing("\xe3\x81\x8b", 1);
    editing("\xe3\x81\x8b\xe3\x81\xaa", 0, 1);
    EXPECT_EQ(call("_probe_editor_marked_location"), 1);
    EXPECT_EQ(call("_probe_editor_marked_length"), 2);
    EXPECT_EQ(call("_probe_editor_selection"), 101) << "the IME's own selection inside the composition";
    commit("\xe4\xbb\xae\xe5\x90\x8d");
    EXPECT_EQ(call("_probe_editor_length"), 3);
    EXPECT_EQ(at(0), 'a');
    EXPECT_EQ(at(1), 0x4eee);
    EXPECT_EQ(at(2), 0x540d);
    EXPECT_EQ(call("_probe_editor_marked_length"), -1);
    EXPECT_EQ(call("_probe_editor_selection"), 300);
}

TEST_F(DarwinAppKitTextInput, BackspaceWhileComposingBelongsToTheInputMethod) {
    commit("x");
    editing("\xe3\x81\x8b\xe3\x81\xaa", 2);
    key(51, "\x7f");
    EXPECT_EQ(call("_probe_editor_length"), 3) << "the key did not delete committed text";
    editing("\xe3\x81\x8b", 1);
    EXPECT_EQ(call("_probe_editor_length"), 2);
    EXPECT_EQ(call("_probe_editor_marked_length"), 1);
    editing("", -1);
    EXPECT_EQ(call("_probe_editor_length"), 1);
    EXPECT_EQ(at(0), 'x');
    key(51, "\x7f");
    EXPECT_EQ(call("_probe_editor_length"), 0);
}

TEST_F(DarwinAppKitTextInput, TextArrivesOnceWhenKeysCarryNoCharacters) {
    key(0, "", "a");
    commit("a");
    key(1, "", "s");
    EXPECT_EQ(call("_probe_editor_length"), 1);
    EXPECT_EQ(at(0), 'a');
}

TEST_F(DarwinAppKitTextInput, ShiftedAndAltGrTextComesThroughAsTyped) {
    key(0, "", "A");
    commit("A");
    key(19, "", "2");
    commit("@");
    commit("\xe2\x82\xac");
    EXPECT_EQ(call("_probe_editor_length"), 3);
    EXPECT_EQ(at(0), 'A');
    EXPECT_EQ(at(1), '@');
    EXPECT_EQ(at(2), 0x20ac);
}

class DarwinAppKitComposer : public DarwinAppKit {
protected:
    void SetUp() override {
        DarwinAppKit::SetUp();
        ASSERT_EQ(call("_probe_composer_setup"), 1);
    }

    // Every event in one poll, as fast typing arrives within a frame.
    void together(std::vector<appkit::RawEvent> events) {
        for (appkit::RawEvent& event : events) {
            event.window = window_;
            backend()->inject(std::move(event));
        }
        call("_probe_pump");
        call("_probe_pump");
    }

    static appkit::RawEvent typed(appkit::EventKind kind, const char* text) {
        appkit::RawEvent event;
        event.kind = kind;
        event.text = text;
        return event;
    }
};

TEST_F(DarwinAppKitComposer, TextTypedWithinOnePollIsAllCommitted) {
    together({typed(appkit::EventKind::kTextInput, "a"), typed(appkit::EventKind::kTextInput, "b")});
    EXPECT_EQ(call("_probe_composed"), 'a' * 256 + 'b');
}

TEST_F(DarwinAppKitComposer, KeysCarryingTextWithinOnePollAreAllCommitted) {
    appkit::RawEvent a = typed(appkit::EventKind::kKeyDown, "a");
    a.key = 0;
    appkit::RawEvent slash = typed(appkit::EventKind::kKeyDown, "/");
    slash.key = 44;
    together({a, slash});
    EXPECT_EQ(call("_probe_composed"), 'a' * 256 + '/');
}

struct AlertLog {
    std::mutex lock;
    std::vector<AlertRequest> asked;
    std::optional<std::size_t> answer;
    std::vector<appkit::RawEvent> arriving;
};
AlertLog g_alerts;

std::optional<std::size_t> RecordAlert(const AlertRequest& alert) {
    std::vector<appkit::RawEvent> arriving;
    {
        const std::lock_guard guard(g_alerts.lock);
        g_alerts.asked.push_back(alert);
        arriving.swap(g_alerts.arriving);
    }
    if (!arriving.empty()) {
        auto* headless = static_cast<appkit::HeadlessBackend*>(&appkit_backend());
        for (appkit::RawEvent& event : arriving) headless->inject(std::move(event));
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    const std::lock_guard guard(g_alerts.lock);
    return g_alerts.answer;
}

class DarwinAppKitAlert : public DarwinAppKit {
protected:
    void SetUp() override {
        DarwinAppKit::SetUp();
        const std::lock_guard guard(g_alerts.lock);
        g_alerts.asked.clear();
        g_alerts.arriving.clear();
        g_alerts.answer = 1;
        set_alert_handler(RecordAlert);
    }
    void TearDown() override { set_alert_handler(nullptr); }

    std::vector<AlertRequest> asked() {
        const std::lock_guard guard(g_alerts.lock);
        return g_alerts.asked;
    }
};

TEST_F(DarwinAppKitAlert, AModalAlertAsksTheHandlerAndReturnsTheButtonPicked) {
    EXPECT_EQ(call("_probe_alert_modal"), 1001);
    const std::vector<AlertRequest> alerts = asked();
    ASSERT_EQ(alerts.size(), 1U);
    EXPECT_EQ(alerts[0].message, "Roblox");
    EXPECT_EQ(alerts[0].informative, "Authentication failed.\n\nError Code: 403");
    EXPECT_EQ(alerts[0].buttons, (std::vector<std::string>{"Retry", "Cancel"}));
}

TEST_F(DarwinAppKitAlert, AModalAlertKeepsTheWindowAnsweringButHoldsBackInput) {
    appkit::RawEvent key;
    key.kind = appkit::EventKind::kKeyDown;
    key.key = 36;
    key.window = window_;
    appkit::RawEvent resize;
    resize.kind = appkit::EventKind::kWindowResized;
    resize.dx = 500;
    resize.dy = 400;
    resize.window = window_;
    {
        const std::lock_guard guard(g_alerts.lock);
        g_alerts.arriving = {key, resize};
    }
    const int keys = call("_probe_key_total");
    const int resizes = call("_probe_resizes");
    EXPECT_EQ(call("_probe_alert_modal"), 1001);
    EXPECT_EQ(call("_probe_key_total"), keys) << "keys pressed at the game while the alert is up are dropped";
    EXPECT_EQ(call("_probe_resizes"), resizes + 1) << "window changes still reach the game";
}

TEST_F(DarwinAppKitAlert, AnAlertWithNoButtonsOffersOk) {
    EXPECT_EQ(call("_probe_alert_without_buttons"), 1000) << "the handler's 1 is not a button here";
    const std::vector<AlertRequest> alerts = asked();
    ASSERT_EQ(alerts.size(), 1U);
    EXPECT_EQ(alerts[0].buttons, (std::vector<std::string>{"OK"}));
}

struct ColorLog {
    std::mutex lock;
    std::vector<std::string> asked;
    std::optional<std::string> answer;
    bool hold = false;
    bool stopped = false;
};
ColorLog g_colors;

std::optional<std::string> RecordColor(const std::string& color, const std::stop_token& stop) {
    bool hold = false;
    {
        const std::lock_guard guard(g_colors.lock);
        g_colors.asked.push_back(color);
        hold = g_colors.hold;
    }
    for (int i = 0; hold && i < 1000 && !stop.stop_requested(); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    const std::lock_guard guard(g_colors.lock);
    g_colors.stopped = stop.stop_requested();
    return g_colors.answer;
}

class DarwinAppKitColor : public DarwinAppKit {
protected:
    void SetUp() override {
        DarwinAppKit::SetUp();
        use_host_displays(true);
        const std::lock_guard guard(g_colors.lock);
        g_colors.asked.clear();
        g_colors.answer = "#0080ff";
        g_colors.hold = g_colors.stopped = false;
        set_color_handler(RecordColor);
    }
    void TearDown() override {
        set_color_handler(nullptr);
        use_host_displays(false);
    }

    int modal(int alpha) { return probe<int (*)(int)>(linker_, "_probe_color_modal")(alpha); }
    template <typename Done>
    bool pump_until(Done done) {
        for (int i = 0; i < 400 && !done(); ++i) {
            call("_probe_pump");
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return done();
    }
    std::vector<std::string> asked() {
        const std::lock_guard guard(g_colors.lock);
        return g_colors.asked;
    }
    bool stopped() {
        const std::lock_guard guard(g_colors.lock);
        return g_colors.stopped;
    }
};

TEST_F(DarwinAppKitColor, AModalPickerTakesTheColorAndPressesOk) {
    EXPECT_EQ(modal(0), 1);
    EXPECT_EQ(asked(), (std::vector<std::string>{"#ff3300"}));
    EXPECT_EQ(call("_probe_color_picked"), 0x0080ff);
    EXPECT_EQ(call("_probe_color_opacity"), 255);
    EXPECT_EQ(call("_probe_color_changes"), 1);
    EXPECT_EQ(call("_probe_color_closes"), 1);
    EXPECT_EQ(call("_probe_color_visible"), 0);
}

TEST_F(DarwinAppKitColor, APickerWithOpacityPassesItBothWays) {
    {
        const std::lock_guard guard(g_colors.lock);
        g_colors.answer = "#330080ff";
    }
    EXPECT_EQ(modal(1), 1);
    EXPECT_EQ(asked(), (std::vector<std::string>{"#66ff3300"}));
    EXPECT_EQ(call("_probe_color_picked"), 0x0080ff);
    EXPECT_EQ(call("_probe_color_opacity"), 0x33);
}

TEST_F(DarwinAppKitColor, CancelPressesCancelAndLeavesTheColor) {
    for (const auto& answer : {std::optional<std::string>(), std::optional<std::string>("blue")}) {
        {
            const std::lock_guard guard(g_colors.lock);
            g_colors.answer = answer;
        }
        EXPECT_EQ(modal(0), 0);
        EXPECT_EQ(call("_probe_color_changes"), 0);
        EXPECT_EQ(call("_probe_color_visible"), 0);
    }
}

TEST_F(DarwinAppKitColor, APickerShownWithoutAModalLoopAnswersLater) {
    EXPECT_EQ(call("_probe_color_show"), 1);
    EXPECT_EQ(call("_probe_color_code"), -1);
    EXPECT_TRUE(pump_until([&] { return call("_probe_color_code") == 1; }));
    EXPECT_EQ(call("_probe_color_picked"), 0x0080ff);
    EXPECT_EQ(call("_probe_color_visible"), 0);
}

TEST_F(DarwinAppKitColor, ClosingThePanelStopsThePickerAndDropsItsAnswer) {
    {
        const std::lock_guard guard(g_colors.lock);
        g_colors.hold = true;
    }
    EXPECT_EQ(call("_probe_color_show"), 1);
    EXPECT_TRUE(pump_until([&] { return !asked().empty(); }));
    EXPECT_EQ(call("_probe_color_close"), 0);
    EXPECT_EQ(call("_probe_color_closes"), 1);
    EXPECT_TRUE(pump_until([&] { return stopped(); }));
    for (int i = 0; i < 10; ++i) {
        call("_probe_pump");
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    EXPECT_EQ(call("_probe_color_code"), -1);
    EXPECT_EQ(call("_probe_color_changes"), 0);
    EXPECT_EQ(call("_probe_color_close"), 0);
    EXPECT_EQ(call("_probe_color_closes"), 1) << "a closed panel doesn't close again";
}

TEST_F(DarwinAppKitColor, WithNothingToShowItTheModalPickerEndsAtOnce) {
    constexpr int kModalAbort = -1001;
    set_color_handler(nullptr);
    EXPECT_EQ(modal(0), kModalAbort);
    set_color_handler(RecordColor);
    use_host_displays(false);
    EXPECT_EQ(modal(0), kModalAbort);
    EXPECT_TRUE(asked().empty());
}

TEST_F(DarwinAppKit, AppearanceFollowsTheDesktopScheme) {
    set_appearance(appkit::Appearance::kDark);
    EXPECT_EQ(call("_probe_appearance_is_dark"), 1);
    EXPECT_EQ(call("_probe_appearance_name_is_dark"), 1);
    set_appearance(appkit::Appearance::kLight);
    EXPECT_EQ(call("_probe_appearance_is_dark"), 0);
    EXPECT_EQ(call("_probe_appearance_name_is_dark"), 0);
}

TEST_F(DarwinAppKitAlert, WithNoDialogTheFirstButtonIsTaken) {
    {
        const std::lock_guard guard(g_alerts.lock);
        g_alerts.answer = std::nullopt;
    }
    EXPECT_EQ(call("_probe_alert_modal"), 1000);
    set_alert_handler(nullptr);
    EXPECT_EQ(call("_probe_alert_modal"), 1000);
    EXPECT_EQ(asked().size(), 1U);
}

template <typename F>
F host(const loader::HostLibrary& library, const char* name) {
    const auto address = library.find(name);
    return address ? reinterpret_cast<F>(*address) : nullptr;
}

// Klipper refills an emptied clipboard from its history, which must not drop what the client just copied.
TEST_F(DarwinAppKit, ACopyWithoutTextSurvivesAClipboardManager) {
    const loader::HostLibrary services = make_applicationservices();
    const auto text = [](const char* utf8) {
        return objc::send<objc::Id>(reinterpret_cast<objc::Id>(objc::class_named("NSString")),
                                    objc::sel_register("stringWithUTF8String:"), utf8);
    };
    const auto synchronize = host<std::uint32_t (*)(void*)>(services, "_PasteboardSynchronize");
    const auto count = [&](void* board) {
        unsigned long items = 0;
        EXPECT_EQ(host<std::int32_t (*)(void*, unsigned long*)>(services, "_PasteboardGetItemCount")(board, &items), 0);
        return items;
    };
    void* board = nullptr;
    ASSERT_EQ(host<std::int32_t (*)(void*, void**)>(services, "_PasteboardCreate")(
                  text("com.apple.pasteboard.clipboard"), &board),
              0);
    backend()->set_clipboard("earlier");
    ASSERT_EQ(host<std::int32_t (*)(void*)>(services, "_PasteboardClear")(board), 0);
    EXPECT_EQ(backend()->clipboard(), "");
    objc::Id bytes = objc::send<objc::Id>(text("part"), objc::sel_register("dataUsingEncoding:"), std::uint64_t{4});
    ASSERT_EQ(host<std::int32_t (*)(void*, void*, void*, void*, std::uint32_t)>(services, "_PasteboardPutItemFlavor")(
                  board, &board, text("com.example.model"), bytes, 0),
              0);

    backend()->set_clipboard("earlier");
    EXPECT_EQ(synchronize(board), 2U) << "still the client's";
    EXPECT_EQ(count(board), 1U);

    backend()->set_clipboard("new");
    EXPECT_EQ(synchronize(board), 1U) << "a new copy elsewhere replaces it";
    host<std::int32_t (*)(void*)>(services, "_PasteboardClear")(board);
}

// Studio copies an instance as its own format, with JSON of it as text. Another Studio that gets only the text pastes
// the instance without its children.
class DarwinAppKitStudioCopy : public DarwinAppKit {
protected:
    using Keeper = std::int32_t (*)(void*, void*, objc::Id, void*);
    using Put = std::int32_t (*)(void*, void*, void*, void*, std::uint32_t);
    static constexpr const char* kType = "application/x-roblox-studio";
    static constexpr const char* kFlavor = "com.trolltech.anymime.application--x-roblox-studio";
    static constexpr const char* kText = "public.utf8-plain-text";

    static objc::Id text(const char* utf8) {
        return objc::send<objc::Id>(reinterpret_cast<objc::Id>(objc::class_named("NSString")),
                                    objc::sel_register("stringWithUTF8String:"), utf8);
    }
    static objc::Id data(const char* utf8) {
        return objc::send<objc::Id>(text(utf8), objc::sel_register("dataUsingEncoding:"), std::uint64_t{4});
    }
    static objc::Id png() {
        return objc::send<objc::Id>(reinterpret_cast<objc::Id>(objc::class_named("NSData")),
                                    objc::sel_register("dataWithBytes:length:"), "\x89PNG", std::uint64_t{4});
    }
    void SetUp() override {
        DarwinAppKit::SetUp();
        put_ = host<Put>(services_, "_PasteboardPutItemFlavor");
        ASSERT_EQ(host<std::int32_t (*)(void*, void**)>(services_, "_PasteboardCreate")(
                      text("com.apple.pasteboard.clipboard"), &board_),
                  0);
        clear();
        synchronize();
    }
    void TearDown() override {
        host<std::int32_t (*)(void*, Keeper, void*)>(services_, "_PasteboardSetPromiseKeeper")(board_, nullptr,
                                                                                               nullptr);
        clear();
        DarwinAppKit::TearDown();
    }
    void clear() { EXPECT_EQ(host<std::int32_t (*)(void*)>(services_, "_PasteboardClear")(board_), 0); }
    std::uint32_t synchronize() { return host<std::uint32_t (*)(void*)>(services_, "_PasteboardSynchronize")(board_); }
    void copy_elsewhere(const std::string& words, const std::string& model) {
        backend()->set_clipboard_formats(words, {{kType, model}});
        ++backend()->other_copies;
    }
    std::string pasted(const char* flavor) {
        void* item = nullptr;
        if (host<std::int32_t (*)(void*, long, void**)>(services_, "_PasteboardGetItemIdentifier")(board_, 1, &item) !=
            0)
            return "no item";
        objc::Id bytes = nullptr;
        if (host<std::int32_t (*)(void*, void*, void*, objc::Id*)>(services_, "_PasteboardCopyItemFlavorData")(
                board_, item, text(flavor), &bytes) != 0)
            return "no flavor";
        const auto size = objc::send<std::uint64_t>(bytes, objc::sel_register("length"));
        std::string out(objc::send<const char*>(bytes, objc::sel_register("bytes")), size);
        objc::release(bytes);
        return out;
    }

    const loader::HostLibrary services_ = make_applicationservices();
    void* board_ = nullptr;
    static inline Put put_ = nullptr;
};

TEST_F(DarwinAppKitStudioCopy, ReachesTheDesktopWholeAndInOneWrite) {
    const Keeper keeper = [](void* board, void* item, objc::Id type, void*) -> std::int32_t {
        const std::string_view name = objc::send<const char*>(type, objc::sel_register("UTF8String"));
        return put_(board, item, type, data(name == kFlavor ? "model with children" : "json"), 0);
    };
    host<std::int32_t (*)(void*, Keeper, void*)>(services_, "_PasteboardSetPromiseKeeper")(board_, keeper, nullptr);
    const int before = backend()->clipboard_writes;
    ASSERT_EQ(put_(board_, &board_, text(kFlavor), nullptr, 0), 0);
    ASSERT_EQ(put_(board_, &board_, text(kText), nullptr, 0), 0);
    call("_probe_pump");
    EXPECT_EQ(backend()->clipboard(), "json");
    EXPECT_EQ(backend()->clipboard_data(kType), "model with children");
    EXPECT_EQ(backend()->clipboard_writes, before + 1);
    EXPECT_EQ(synchronize(), 2U) << "still the client's";
}

TEST_F(DarwinAppKitStudioCopy, FromAnotherStudioIsPastedWhole) {
    copy_elsewhere("json", "model with children");
    EXPECT_EQ(synchronize(), 1U);
    EXPECT_EQ(pasted(kFlavor), "model with children");
    EXPECT_EQ(pasted(kText), "json");
    EXPECT_EQ(synchronize(), 0U);

    copy_elsewhere("json", "a second model");
    EXPECT_EQ(synchronize(), 1U) << "the text alone doesn't tell them apart";
    EXPECT_EQ(pasted(kFlavor), "a second model");
}

TEST_F(DarwinAppKitStudioCopy, WithoutTextReplacesTheClientsOwn) {
    ASSERT_EQ(put_(board_, &board_, text(kFlavor), data("own model"), 0), 0);
    EXPECT_EQ(backend()->clipboard_data(kType), "own model");
    copy_elsewhere("", "their model");
    EXPECT_EQ(synchronize(), 1U);
    EXPECT_EQ(pasted(kFlavor), "their model");
    EXPECT_EQ(pasted(kText), "no flavor");

    backend()->set_clipboard("");
    ++backend()->other_copies;
    EXPECT_EQ(synchronize(), 1U) << "the other Studio closed";
    EXPECT_EQ(pasted(kFlavor), "no item");
}

TEST_F(DarwinAppKitStudioCopy, StaysTheClientsAfterAnUnseenCopyElsewhere) {
    copy_elsewhere("theirs", "their model");
    clear();
    ASSERT_EQ(put_(board_, &board_, text(kFlavor), data("own model"), 0), 0);
    ASSERT_EQ(put_(board_, &board_, text("com.example.model"), data("part"), 0), 0);
    EXPECT_EQ(synchronize(), 2U);
    EXPECT_EQ(pasted("com.example.model"), "part");
}

TEST_F(DarwinAppKitStudioCopy, PutBackByAClipboardManagerDoesNotReplaceANewCopy) {
    copy_elsewhere("json", "their model");
    EXPECT_EQ(synchronize(), 1U);
    clear();
    ASSERT_EQ(put_(board_, &board_, text("com.example.model"), data("part"), 0), 0);
    copy_elsewhere("json", "their model");
    EXPECT_EQ(synchronize(), 2U);
    EXPECT_EQ(pasted("com.example.model"), "part");
}

TEST_F(DarwinAppKitStudioCopy, KeepsItsPicture) {
    for (const bool picture_first : {true, false}) {
        clear();
        const std::pair<const char*, objc::Id> model{kFlavor, data("own model")}, picture{"public.tiff", png()};
        for (const auto& [flavor, bytes] : {picture_first ? picture : model, picture_first ? model : picture}) {
            ASSERT_EQ(put_(board_, &board_, text(flavor), bytes, 0), 0);
        }
        EXPECT_EQ(backend()->clipboard_data(kType), "own model");
        EXPECT_EQ(backend()->clipboard_data("image/png"), "\x89PNG");
    }
}

#ifdef NIGHTCAP_TEST_CG_DRAWS
// Qt's way of copying a picture: it promises a TIFF and encodes it with ImageIO when asked for it.
TEST_F(DarwinAppKit, ACopiedPictureReachesTheDesktopAsAPng) {
    const loader::HostLibrary services = make_applicationservices();
    static const loader::HostLibrary imageio = make_imageio();
    static const loader::HostLibrary graphics = make_coregraphics();
    const auto text = [](const char* utf8) {
        return objc::send<objc::Id>(reinterpret_cast<objc::Id>(objc::class_named("NSString")),
                                    objc::sel_register("stringWithUTF8String:"), utf8);
    };
    using Keeper = std::int32_t (*)(void*, void*, objc::Id, void*);
    using Put = std::int32_t (*)(void*, void*, void*, void*, std::uint32_t);
    static Put put;
    put = host<Put>(services, "_PasteboardPutItemFlavor");
    const Keeper keeper = [](void* board, void* item, objc::Id type, void*) -> std::int32_t {
        static const std::uint32_t pixels[2] = {0xffff0000, 0x80000080};
        const auto provider = host<void* (*)(void*, const void*, std::size_t, void*)>(
            graphics, "_CGDataProviderCreateWithData")(nullptr, pixels, sizeof pixels, nullptr);
        const auto space = host<void* (*)(void*)>(
            graphics, "_CGColorSpaceCreateWithName")(*host<objc::Id*>(graphics, "_kCGColorSpaceSRGB"));
        constexpr std::uint32_t kPremultipliedArgb = 2 | 2u << 12;
        const auto image = host<void* (*)(std::size_t, std::size_t, std::size_t, std::size_t, std::size_t, void*,
                                          std::uint32_t, void*, const double*, bool, std::int32_t)>(
            graphics, "_CGImageCreate")(2, 1, 8, 32, 8, space, kPremultipliedArgb, provider, nullptr, false, 0);
        objc::Id data = objc::send<objc::Id>(reinterpret_cast<objc::Id>(objc::class_named("NSMutableData")),
                                             objc::sel_register("data"));
        void* encoder = host<void* (*)(void*, void*, std::size_t, void*)>(imageio, "_CGImageDestinationCreateWithData")(
            data, type, 1, nullptr);
        if (encoder == nullptr) return -1;
        host<void (*)(void*, void*, void*)>(imageio, "_CGImageDestinationAddImage")(encoder, image, nullptr);
        if (!host<bool (*)(void*)>(imageio, "_CGImageDestinationFinalize")(encoder)) return -1;
        objc::release(static_cast<objc::Id>(encoder));
        return put(board, item, type, data, 0);
    };
    void* board = nullptr;
    ASSERT_EQ(host<std::int32_t (*)(void*, void**)>(services, "_PasteboardCreate")(
                  text("com.apple.pasteboard.clipboard"), &board),
              0);
    host<std::int32_t (*)(void*)>(services, "_PasteboardClear")(board);
    host<std::int32_t (*)(void*, Keeper, void*)>(services, "_PasteboardSetPromiseKeeper")(board, keeper, nullptr);
    ASSERT_EQ(put(board, &board, text("public.tiff"), nullptr, 0), 0);
    call("_probe_pump");

    const std::string png = backend()->clipboard_image();
    ASSERT_GT(png.size(), 33U);
    EXPECT_EQ(png.substr(0, 8), "\x89PNG\r\n\x1a\n");
    EXPECT_EQ(png.substr(16, 8), std::string("\0\0\0\2\0\0\0\1", 8)) << "two pixels by one";

    ASSERT_EQ(put(board, &board, text("public.utf8-plain-text"),
                  objc::send<objc::Id>(text("words"), objc::sel_register("dataUsingEncoding:"), std::uint64_t{4}), 0),
              0);
    EXPECT_EQ(backend()->clipboard(), "words");
    EXPECT_EQ(backend()->clipboard_image(), "") << "one copy replaces the other";
    host<std::int32_t (*)(void*, Keeper, void*)>(services, "_PasteboardSetPromiseKeeper")(board, nullptr, nullptr);
    host<std::int32_t (*)(void*)>(services, "_PasteboardClear")(board);
}
#endif

class DarwinAppKitDrags : public DarwinAppKit {
protected:
    void SetUp() override {
        DarwinAppKit::SetUp();
        use_host_displays(true);
    }
    void TearDown() override {
        call("_probe_close_popups");
        use_host_displays(false);
    }
    void open(bool as_session) { probe<int (*)(int)>(linker_, "_probe_drag_views")(as_session ? 1 : 0); }
    void answer(int operation) { probe<int (*)(int)>(linker_, "_probe_drop_answer")(operation); }
    std::string log() { return probe<const char* (*)()>(linker_, "_probe_drag_log")(); }
    void queue(appkit::EventKind kind, double x, double y) {
        appkit::RawEvent event;
        event.kind = kind;
        event.window = window_;
        event.x = x, event.y = y;
        backend()->inject(std::move(event));
    }
    void send(appkit::EventKind kind, double x, double y) {
        queue(kind, x, y);
        call("_probe_pump");
    }
    void press_escape() {
        appkit::RawEvent event;
        event.kind = appkit::EventKind::kKeyDown;
        event.key = 53;
        deliver(event);
    }
};

TEST_F(DarwinAppKitDrags, ADragThatArrivesAllAtOnceIsDroppedOnTheViewUnderIt) {
    using enum appkit::EventKind;
    open(false);
    queue(kMouseDown, 50, 150);
    queue(kMouseDragged, 100, 150);
    queue(kMouseDragged, 300, 150);
    queue(kMouseDragged, 310, 140);
    queue(kMouseUp, 320, 130);
    call("_probe_pump");
    EXPECT_EQ(log(), "EUPC1r");
    EXPECT_EQ(call("_probe_drop_x"), 320);
    EXPECT_EQ(call("_probe_drop_y"), 170);
    EXPECT_EQ(call("_probe_drop_mask"), 17);
    EXPECT_EQ(backend()->cursor_shape(), 0);
}

TEST_F(DarwinAppKitDrags, TheCursorShowsThePictureAndWhereItCannotDrop) {
    using enum appkit::EventKind;
    open(true);
    send(kMouseDown, 50, 150);
    EXPECT_EQ(log(), "b");
    ASSERT_EQ(backend()->cursor_shape(), 3);
    const appkit::HeadlessBackend::CursorPicture shown = backend()->cursor_picture();
    EXPECT_EQ(shown.width, 13);
    EXPECT_EQ(shown.height, 20);
    EXPECT_EQ(shown.hot_x, 1);
    EXPECT_EQ(shown.hot_y, 1);
    ASSERT_EQ(shown.rgba.size(), std::size_t{13 * 20 * 4});
    EXPECT_EQ(std::vector(shown.rgba.begin(), shown.rgba.begin() + 4), (std::vector<unsigned char>{255, 0, 0, 255}));
    const auto tip = shown.rgba.begin() + (13 + 1) * 4;
    EXPECT_EQ(std::vector(tip, tip + 4), (std::vector<unsigned char>{0, 0, 0, 255}));

    send(kMouseDragged, 60, 150);
    EXPECT_EQ(backend()->cursor_shape(), 9);
    send(kMouseDragged, 300, 150);
    EXPECT_EQ(backend()->cursor_shape(), 3);
    answer(0);
    send(kMouseDragged, 310, 150);
    EXPECT_EQ(backend()->cursor_shape(), 9);
    send(kMouseUp, 310, 150);
    EXPECT_EQ(log(), "bEUX0") << "a refused drop";
    EXPECT_EQ(backend()->cursor_shape(), 0);
}

TEST_F(DarwinAppKitDrags, EscapeCancelsUntilTheButtonIsUp) {
    using enum appkit::EventKind;
    open(true);
    send(kMouseDown, 50, 150);
    send(kMouseDragged, 300, 150);
    press_escape();
    EXPECT_EQ(log(), "bEX0");
    EXPECT_EQ(backend()->cursor_shape(), 0);
    send(kMouseDragged, 310, 150);
    EXPECT_EQ(log(), "bEX0");
    send(kMouseUp, 310, 150);
    EXPECT_EQ(log(), "bEX0u");
}

TEST_F(DarwinAppKitDrags, AMoveWithNoButtonDownEndsTheDrag) {
    using enum appkit::EventKind;
    open(true);
    send(kMouseDown, 50, 150);
    send(kMouseDragged, 300, 150);
    send(kMouseMoved, 310, 150);
    EXPECT_EQ(log(), "bEX0");
}

// The window that was pressed gets the pointer's events until the release, also over a popup.
TEST_F(DarwinAppKitDrags, APopupOnTopTakesTheDrop) {
    using enum appkit::EventKind;
    open(true);
    call("_probe_drop_menu");
    send(kMouseDown, 150, 200);
    send(kMouseDragged, 50, 60);
    send(kMouseUp, 50, 60);
    EXPECT_EQ(log(), "bEUPC1");
    EXPECT_EQ(call("_probe_drop_x"), 30);
    EXPECT_EQ(call("_probe_drop_y"), 40);
}

TEST_F(DarwinAppKitDrags, ADragLeavesItsWindowForAnother) {
    using enum appkit::EventKind;
    using Drag = appkit::HeadlessBackend::WindowDrag;
    open(true);
    const int first = window_, second = call("_probe_drop_window");
    const auto drag_to = [&](int window, appkit::EventKind kind, double x, double y) {
        window_ = window;
        send(kind, x, y);
        window_ = first;
    };
    send(kMouseDown, 50, 150);
    EXPECT_EQ(backend()->window_drag, Drag::kAccepted);
    drag_to(first, kMouseDragged, -32000, -32000);
    EXPECT_EQ(backend()->window_drag, Drag::kRefused) << "there is nothing to drop on";
    drag_to(second, kMouseDragged, 30, 40);
    EXPECT_EQ(backend()->window_drag, Drag::kAccepted);
    drag_to(second, kMouseUp, 30, 40);
    EXPECT_EQ(log(), "bEUPC1");
    EXPECT_EQ(call("_probe_drop_x"), 30);
    EXPECT_EQ(call("_probe_drop_y"), 60);
    EXPECT_EQ(backend()->window_drag, Drag::kNone);
}

TEST_F(DarwinAppKitDrags, FilesFromAnotherAppAreDroppedAsLinks) {
    const loader::HostLibrary services = make_applicationservices();
    open(false);
    appkit::RawEvent drop;
    drop.kind = appkit::EventKind::kDrop;
    drop.x = 300, drop.y = 150;
    drop.files = {"/tmp/a b.rbxl", "/tmp/tree.fbx"};
    deliver(drop);
    EXPECT_EQ(log(), "EPC");
    EXPECT_EQ(call("_probe_drop_mask"), 1);

    void* name = probe<void* (*)()>(linker_, "_probe_drop_board_name")();
    ASSERT_NE(name, nullptr);
    void* board = nullptr;
    ASSERT_EQ(host<std::int32_t (*)(void*, void**)>(services, "_PasteboardCreate")(name, &board), 0);
    unsigned long items = 0;
    EXPECT_EQ(host<std::int32_t (*)(void*, unsigned long*)>(services, "_PasteboardGetItemCount")(board, &items), 0);
    EXPECT_EQ(items, 2U);
    void* first = nullptr;
    ASSERT_EQ(host<std::int32_t (*)(void*, long, void**)>(services, "_PasteboardGetItemIdentifier")(board, 1, &first),
              0);
    const auto type = objc::send<objc::Id>(reinterpret_cast<objc::Id>(objc::class_named("NSString")),
                                           objc::sel_register("stringWithUTF8String:"), "public.file-url");
    objc::Id data = nullptr;
    ASSERT_EQ(host<std::int32_t (*)(void*, void*, objc::Id, objc::Id*)>(services, "_PasteboardCopyItemFlavorData")(
                  board, first, type, &data),
              0);
    const auto size = objc::send<std::uint64_t>(data, objc::sel_register("length"));
    const auto* bytes = objc::send<const char*>(data, objc::sel_register("bytes"));
    EXPECT_EQ(std::string(bytes, size), "file:///tmp/a%20b.rbxl");
}

TEST_F(DarwinAppKitDrags, ThePlayersDragsReturnAtOnceAndLeaveItTheRelease) {
    using enum appkit::EventKind;
    use_host_displays(false);
    open(false);
    queue(kMouseDown, 50, 150);
    queue(kMouseDragged, 300, 150);
    queue(kMouseUp, 300, 150);
    call("_probe_pump");
    EXPECT_EQ(log(), "rdu");
}

TEST_F(DarwinAppKit, PrintInfoHandsOutPrintCoreObjects) {
    const loader::HostLibrary services = make_applicationservices();
    const auto session_error = host<std::int32_t (*)(void*)>(services, "_PMSessionError");
    const auto copies = host<std::int32_t (*)(void*, std::uint32_t*)>(services, "_PMGetCopies");
    void* session = probe<void* (*)()>(linker_, "_probe_print_session")();
    ASSERT_NE(session, nullptr);
    EXPECT_EQ(session_error(session), 0);
    EXPECT_EQ(probe<void* (*)()>(linker_, "_probe_print_session")(), session);
    std::uint32_t count = 0;
    EXPECT_EQ(copies(probe<void* (*)()>(linker_, "_probe_print_settings")(), &count), 0);
    EXPECT_EQ(count, 1U);
    EXPECT_EQ(copies(session, &count), -50);
}

TEST_F(DarwinAppKit, PrintCoreKeepsSettingsAndHasNoPrinters) {
    const loader::HostLibrary services = make_applicationservices();
    const loader::HostLibrary cf = make_corefoundation();
    struct Rect {
        double top, left, bottom, right;
    };
    const auto create = [&](const char* name) {
        void* object = nullptr;
        EXPECT_EQ(host<std::int32_t (*)(void**)>(services, name)(&object), 0);
        return object;
    };
    const auto release = host<std::int32_t (*)(void*)>(services, "_PMRelease");
    void* session = create("_PMCreateSession");
    void* settings = create("_PMCreatePrintSettings");
    void* format = create("_PMCreatePageFormat");

    std::uint32_t value = 0;
    ASSERT_EQ(host<std::int32_t (*)(void*, std::uint32_t, unsigned char)>(services, "_PMSetCopies")(settings, 3, 0), 0);
    ASSERT_EQ(host<std::int32_t (*)(void*, std::uint32_t*)>(services, "_PMGetCopies")(settings, &value), 0);
    EXPECT_EQ(value, 3U);
    ASSERT_EQ(host<std::int32_t (*)(void*, std::uint32_t*)>(services, "_PMGetLastPage")(settings, &value), 0);
    EXPECT_EQ(value, 0xffffffffU);
    EXPECT_EQ(host<std::int32_t (*)(void*, std::uint32_t)>(services, "_PMSetDuplex")(settings, 9), -50);

    void* paper = nullptr;
    double height = 0;
    ASSERT_EQ(host<std::int32_t (*)(void*, void**)>(services, "_PMGetPageFormatPaper")(format, &paper), 0);
    ASSERT_EQ(host<std::int32_t (*)(void*, double*)>(services, "_PMPaperGetHeight")(paper, &height), 0);
    EXPECT_TRUE(height == 842 || height == 792) << height;
    ASSERT_EQ(host<std::int32_t (*)(void*, std::uint16_t, unsigned char)>(services, "_PMSetOrientation")(format, 2, 0),
              0);
    Rect sheet{};
    ASSERT_EQ(host<std::int32_t (*)(void*, Rect*)>(services, "_PMGetUnadjustedPaperRect")(format, &sheet), 0);
    EXPECT_EQ(sheet.right - sheet.left, height);

    void* printer = &value;
    EXPECT_EQ(host<std::int32_t (*)(void*, void**)>(services, "_PMSessionGetCurrentPrinter")(session, &printer),
              -30872);
    EXPECT_EQ(printer, nullptr);
    void* printers = nullptr;
    ASSERT_EQ(host<std::int32_t (*)(void*, void**)>(services, "_PMServerCreatePrinterList")(nullptr, &printers), 0);
    ASSERT_NE(printers, nullptr);
    EXPECT_EQ(host<long (*)(void*)>(cf, "_CFArrayGetCount")(printers), 0);
    host<void (*)(void*)>(cf, "_CFRelease")(printers);
    EXPECT_EQ(host<std::int32_t (*)(void*, void*, void*)>(services, "_PMSessionBeginCGDocumentNoDialog")(
                  session, settings, format),
              -30872);
    EXPECT_EQ(host<std::int32_t (*)(void*)>(services, "_PMSessionError")(session), -30872);
    for (void* object : {format, settings, session}) EXPECT_EQ(release(object), 0);
}

TEST_F(DarwinAppKitAlert, ASheetAnswersOnTheMainThreadAfterBeginReturns) {
    EXPECT_EQ(call("_probe_alert_sheet"), -1);
    int answer = -1;
    for (int i = 0; i < 250 && answer == -1; ++i) answer = call("_probe_alert_sheet_answer");
    EXPECT_EQ(answer, 1001);
    ASSERT_EQ(asked().size(), 1U);
    EXPECT_EQ(asked()[0].buttons, (std::vector<std::string>{"Continue", "Cancel"}));
}

class DarwinAppKitFilePanel : public DarwinAppKit {
protected:
    void SetUp() override {
        DarwinAppKit::SetUp();
        use_host_displays(true);
        folder_ = std::filesystem::path(::testing::TempDir()) / ("nightcap-panel-" + std::to_string(::getpid()));
        std::filesystem::create_directories(folder_);
        backend()->file_picker = [this](const appkit::FilePanel& panel, appkit::FilesPicked picked) {
            asked_.push_back(panel);
            const std::size_t turn = asked_.size() - 1;
            if (turn < answers_.size()) return picked(answers_[turn]);
            waiting_ = std::move(picked);
        };
    }
    void TearDown() override {
        backend()->file_picker = nullptr;
        use_host_displays(false);
        std::filesystem::remove_all(folder_);
    }

    int save(int sheet) {
        return probe<int (*)(const char*, int)>(linker_, "_probe_save_panel")(folder_.c_str(), sheet);
    }
    int answer() {
        int code = -1;
        for (int i = 0; i < 25 && code == -1; ++i) code = call("_probe_save_panel_answer");
        return code;
    }
    std::string saved() { return probe<const char* (*)()>(linker_, "_probe_save_panel_path")(); }

    std::filesystem::path folder_;
    std::vector<appkit::FilePanel> asked_;
    std::vector<std::vector<std::string>> answers_;
    appkit::FilesPicked waiting_;
};

TEST_F(DarwinAppKitFilePanel, AnOpenPanelReturnsEveryFilePicked) {
    answers_ = {{"/tmp/a b.fbx", "/tmp/c.obj"}};
    const auto open = probe<int (*)(int)>(linker_, "_probe_open_panel");
    const auto path = probe<const char* (*)(int)>(linker_, "_probe_open_panel_path");
    EXPECT_EQ(open(0), 1);
    EXPECT_STREQ(path(0), "/tmp/a b.fbx");
    EXPECT_STREQ(path(1), "/tmp/c.obj");
    ASSERT_EQ(asked_.size(), 1U);
    EXPECT_EQ(asked_[0].kind, appkit::FilePanel::Kind::kOpen);
    EXPECT_TRUE(asked_[0].many);
    EXPECT_NE(asked_[0].window, 0);
    EXPECT_EQ(asked_[0].title, "Import");
    EXPECT_EQ(asked_[0].accept, "Import");
    EXPECT_EQ(asked_[0].extensions, (std::vector<std::string>{"fbx", "obj"}));
}

TEST_F(DarwinAppKitFilePanel, AnOpenPanelForFoldersOnlyAsksForAFolder) {
    answers_ = {{}};
    EXPECT_EQ(probe<int (*)(int)>(linker_, "_probe_open_panel")(1), 0) << "cancelled";
    ASSERT_EQ(asked_.size(), 1U);
    EXPECT_EQ(asked_[0].kind, appkit::FilePanel::Kind::kFolder);
}

TEST_F(DarwinAppKitFilePanel, ASavePanelAnswersAfterBeginReturns) {
    for (const int sheet : {0, 1}) {
        asked_.clear();
        answers_ = {{(folder_ / "Mine").string()}};
        EXPECT_EQ(save(sheet), -1);
        EXPECT_EQ(call("_probe_save_panel_visible"), 1);
        EXPECT_EQ(answer(), 1);
        EXPECT_EQ(call("_probe_save_panel_visible"), 0);
        EXPECT_EQ(saved(), (folder_ / "Mine.rbxl").string());
        ASSERT_EQ(asked_.size(), 1U);
        EXPECT_EQ(asked_[0].kind, appkit::FilePanel::Kind::kSave);
        EXPECT_EQ(asked_[0].folder, folder_.string());
        EXPECT_EQ(asked_[0].name, "Place");
    }
}

TEST_F(DarwinAppKitFilePanel, ASavedNameWithADotStillGetsItsExtension) {
    for (const auto& [picked, kept] : {std::pair{"Map v1.2", "Map v1.2.rbxl"}, {"Map v1.2.RBXL", "Map v1.2.RBXL"}}) {
        answers_ = {{(folder_ / picked).string()}};
        asked_.clear();
        save(0);
        EXPECT_EQ(answer(), 1);
        EXPECT_EQ(saved(), (folder_ / kept).string());
    }
}

TEST_F(DarwinAppKitFilePanel, ASaveAsksAgainBeforeReplacingAFileTheUserDidNotName) {
    const std::filesystem::path taken = folder_ / "Mine.rbxl";
    std::ofstream(taken) << "place";
    answers_ = {{(folder_ / "Mine").string()}, {}};
    save(0);
    EXPECT_EQ(answer(), 0);
    ASSERT_EQ(asked_.size(), 2U);
    EXPECT_EQ(asked_[1].name, "Mine.rbxl");

    asked_.clear();
    answers_ = {{(folder_ / "Mine").string()}, {taken.string()}};
    save(0);
    EXPECT_EQ(answer(), 1);
    EXPECT_EQ(saved(), taken.string());
}

TEST_F(DarwinAppKitFilePanel, ASavePanelOffersEveryTypeInItsMenuAndChoosesTheOnePicked) {
    struct Case {
        const char* picked;
        const char* saved;
        int chosen, changes;
    };
    const auto offer = probe<void (*)(int)>(linker_, "_probe_offer_file_types");
    offer(1);
    for (const Case& each :
         {Case{"Mine", "Mine.rbxl", 1, 0}, Case{"Mine.rbxl", "Mine.rbxl", 1, 0}, Case{"Mine.RBXLX", "Mine.RBXLX", 0, 1},
          Case{"Mine.rbxmx", "Mine.rbxmx", 2, 1}, Case{"Mine.txt", "Mine.txt", 3, 1}}) {
        SCOPED_TRACE(each.picked);
        asked_.clear();
        answers_ = {{(folder_ / each.picked).string()}};
        save(0);
        EXPECT_EQ(answer(), 1);
        EXPECT_EQ(saved(), (folder_ / each.saved).string());
        EXPECT_EQ(call("_probe_file_type_chosen"), each.chosen);
        EXPECT_EQ(call("_probe_file_type_changes"), each.changes);
        ASSERT_EQ(asked_.size(), 1U);
        const auto& types = asked_[0].types;
        ASSERT_EQ(types.size(), 4U);
        EXPECT_EQ(types[0].name, "Places (*.rbxl)") << "the current type comes first";
        EXPECT_EQ(types[0].extensions, (std::vector<std::string>{"rbxl"}));
        EXPECT_EQ(types[1].extensions, (std::vector<std::string>{"rbxlx"}));
        EXPECT_EQ(types[2].extensions, (std::vector<std::string>{"rbxm", "rbxmx"}));
        EXPECT_TRUE(types[3].extensions.empty());
    }
    offer(0);
}

TEST_F(DarwinAppKitFilePanel, AClosedPanelDropsALateAnswer) {
    save(0);
    ASSERT_TRUE(waiting_);
    probe<void (*)()>(linker_, "_probe_save_panel_close")();
    EXPECT_EQ(call("_probe_save_panel_visible"), 0);
    waiting_({(folder_ / "Late.rbxl").string()});
    EXPECT_EQ(answer(), -1);
}

TEST_F(DarwinAppKitFilePanel, ThePlayersPanelsAreCancelledUnasked) {
    use_host_displays(false);
    EXPECT_EQ(probe<int (*)(int)>(linker_, "_probe_open_panel")(0), 0);
    EXPECT_EQ(save(0), 0);
    EXPECT_EQ(save(1), -1) << "a sheet never answers";
    EXPECT_TRUE(asked_.empty());
}

}  // namespace
}  // namespace nightcap::darwin
