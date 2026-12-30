// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <SDL3/SDL.h>
#include <gtest/gtest.h>

#include <chrono>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string_view>
#include <thread>

#include "nightcap/graphics/surface_commits.h"
#include "window/mouse_grab.h"
#include "window/sdl_mouse.h"
#include "window/x11_pointer.h"

#include <X11/Xlib.h>
#include <X11/extensions/XTest.h>
#undef CursorShape  // Xlib's XQueryBestSize class, not ours

namespace nightcap::window {
namespace {

constexpr int kWindowX = 200, kWindowY = 100, kWidth = 800, kHeight = 600;

struct Pans {
    MouseLock lock;
    static bool Query(void* context, MouseLock* out) {
        *out = static_cast<Pans*>(context)->lock;
        return true;
    }
};

std::uint64_t Frames() { return 0; }
std::uint64_t Millis() { return SDL_GetTicks(); }

class MouseGrabSdlTest : public ::testing::Test {
protected:
    void SetUp() override {
        const char* enabled = std::getenv("NIGHTCAP_POINTER_TEST_XVFB");
        if (enabled == nullptr || std::string_view(enabled) != "1")
            GTEST_SKIP() << "runs under run_xvfb_pointer_test.py";
        ASSERT_TRUE(SDL_Init(SDL_INIT_VIDEO)) << SDL_GetError();
        window_ = SDL_CreateWindow("pointer", kWidth, kHeight, 0);
        ASSERT_NE(window_, nullptr) << SDL_GetError();
        SDL_SetWindowPosition(window_, kWindowX, kWindowY);
        display_ = static_cast<Display*>(
            SDL_GetPointerProperty(SDL_GetWindowProperties(window_), SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr));
        xwindow_ = static_cast<::Window>(
            SDL_GetNumberProperty(SDL_GetWindowProperties(window_), SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0));
        ASSERT_NE(display_, nullptr);
        SDL_SyncWindow(window_);
        Focus(xwindow_);
        mouse_ = std::make_unique<SdlMouse>(window_, false);
        grab_ = std::make_unique<MouseGrab>(*mouse_, GrabClock{&Frames, &Millis});
        ASSERT_TRUE(grab_->AttachLockQuery(&Pans::Query, &client_));
        grab_->SetInGame(true);
        Move(300, 200);
        Dispatch();
    }

    void TearDown() override {
        pointer_.reset();
        grab_.reset();
        mouse_.reset();
        if (other_ != 0) XDestroyWindow(display_, other_);
        if (window_ != nullptr) SDL_DestroyWindow(window_);
        SDL_Quit();
    }

    void Focus(::Window target) {
        XRaiseWindow(display_, target);
        XSetInputFocus(display_, target, RevertToParent, CurrentTime);
        XSync(display_, False);
    }
    void Move(int x, int y) {
        XTestFakeMotionEvent(display_, -1, x, y, CurrentTime);
        XSync(display_, False);
    }
    void Nudge(int dx, int dy) {
        XTestFakeRelativeMotionEvent(display_, dx, dy, CurrentTime);
        XSync(display_, False);
    }
    void Right(bool pressed) {
        XTestFakeButtonEvent(display_, 3, pressed ? True : False, CurrentTime);
        XSync(display_, False);
    }
    void Where(int* x, int* y) {
        ::Window root = 0, child = 0;
        int wx = 0, wy = 0;
        unsigned int mask = 0;
        XQueryPointer(display_, DefaultRootWindow(display_), &root, &child, x, y, &wx, &wy, &mask);
    }

    void Dispatch(int rounds = 20) {
        for (int round = 0; round < rounds; ++round) {
            SDL_PumpEvents();
            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                if (event.type == SDL_EVENT_MOUSE_MOTION && SDL_GetWindowRelativeMouseMode(window_)) {
                    turned_x_ += event.motion.xrel;
                    turned_y_ += event.motion.yrel;
                }
                if (event.type == SDL_EVENT_WINDOW_FOCUS_GAINED) grab_->FocusGained();
                if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) grab_->FocusLost();
                if ((event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP) &&
                    event.button.button == SDL_BUTTON_RIGHT) {
                    grab_->RightButton(event.button.down, WindowPoint{event.button.x, event.button.y});
                }
            }
            grab_->Tick();
            grab_->Pin();
            if (pointer_ != nullptr) {
                if (const std::optional<WindowPoint> at = grab_->HeldAt()) {
                    pointer_->Hold(*at);
                } else {
                    pointer_->Release();
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    }

    void ShowCursorWhileGrabbed() {
        grab_ = std::make_unique<MouseGrab>(*mouse_, GrabClock{&Frames, &Millis}, GrabOptions{true});
        ASSERT_TRUE(grab_->AttachLockQuery(&Pans::Query, &client_));
        grab_->SetInGame(true);
        grab_->FocusGained();
        grab_->ReportCursor(CursorShape::kArrow, nullptr);
        pointer_ = std::make_unique<X11Pointer>(window_);
    }

    void Drag() {
        Right(true);
        Dispatch();
        client_.lock.current_position = true;
        Dispatch();
        ASSERT_TRUE(grabbed());
        for (int i = 0; i < 10; ++i) Nudge(40, 15);
        Dispatch();
    }

    SDL_Window* window_ = nullptr;
    Display* display_ = nullptr;
    ::Window xwindow_ = 0;
    ::Window other_ = 0;
    Pans client_;
    bool grabbed() const { return grab_->shown().grabbed; }

    std::unique_ptr<SdlMouse> mouse_;
    std::unique_ptr<MouseGrab> grab_;
    std::unique_ptr<X11Pointer> pointer_;
    float turned_x_ = 0.0F, turned_y_ = 0.0F;
};

TEST_F(MouseGrabSdlTest, RestoresThePressPositionAfterADrag) {
    ASSERT_TRUE(grab_->focused());
    Drag();
    Right(false);
    client_.lock.current_position = false;
    Dispatch();
    EXPECT_FALSE(grabbed());
    int x = 0, y = 0;
    Where(&x, &y);
    EXPECT_NEAR(x, 300, 1);
    EXPECT_NEAR(y, 200, 1);
}

TEST_F(MouseGrabSdlTest, AnchorsAtThePressNotTheLaterMotion) {
    Right(true);
    Move(500, 400);
    Dispatch(1);
    client_.lock.current_position = true;
    Dispatch();
    ASSERT_TRUE(grabbed());
    Right(false);
    client_.lock.current_position = false;
    Dispatch();
    int x = 0, y = 0;
    Where(&x, &y);
    EXPECT_NEAR(x, 300, 1);
    EXPECT_NEAR(y, 200, 1);
}

// Studio's lock while one of its menus is open. A pump that finds no end is stopped by moving the pointer off the menu.
TEST_F(MouseGrabSdlTest, ALockedPointerReachingAMenuKeepsThePumpGoing) {
    struct Crossings {
        std::function<void()> stop;
        int entered = 0;
    } crossings{[this] { Move(300, 200); }};
    SDL_Window* const menu =
        SDL_CreatePopupWindow(window_, 400, 300, 200, 200, SDL_WINDOW_POPUP_MENU | SDL_WINDOW_NOT_FOCUSABLE);
    ASSERT_NE(menu, nullptr) << SDL_GetError();
    SDL_SyncWindow(menu);
    // SDL raises the window it grabs for. A window manager keeps the menu above it; this one ignores the raise.
    XSetInputFocus(display_, xwindow_, RevertToParent, CurrentTime);
    Display* const manager = XOpenDisplay(nullptr);
    ASSERT_NE(manager, nullptr);
    XSelectInput(manager, DefaultRootWindow(manager), SubstructureRedirectMask);
    XSync(manager, False);
    Dispatch();
    ASSERT_EQ(SDL_GetKeyboardFocus(), window_);
    const SDL_EventFilter count = [](void* context, SDL_Event* event) {
        auto* const seen = static_cast<Crossings*>(context);
        if (event->type == SDL_EVENT_WINDOW_MOUSE_ENTER && ++seen->entered == 500) seen->stop();
        return true;
    };
    SDL_AddEventWatch(count, &crossings);

    OutsideLock lock;
    Right(true);
    Dispatch();
    lock.Follow(window_, false);
    Dispatch();
    ASSERT_EQ(lock.window(), window_);
    Move(kWindowX + 500, kWindowY + 400);
    Dispatch();
    EXPECT_EQ(SDL_GetKeyboardFocus(), window_);
    Right(false);
    Dispatch();
    EXPECT_LT(crossings.entered, 10);
    EXPECT_EQ(SDL_GetMouseFocus(), window_);
    lock.Release();
    Dispatch();

    Move(kWindowX + 480, kWindowY + 380);
    Dispatch();
    EXPECT_EQ(SDL_GetMouseFocus(), menu);
    EXPECT_LT(crossings.entered, 20);
    SDL_RemoveEventWatch(count, &crossings);
    SDL_DestroyWindow(menu);
    XCloseDisplay(manager);
}

TEST_F(MouseGrabSdlTest, FocusLossDoesNotPullThePointerBack) {
    Drag();
    other_ = XCreateSimpleWindow(display_, DefaultRootWindow(display_), 2000, 100, 600, 600, 0, 0, 0);
    XMapWindow(display_, other_);
    XSync(display_, False);
    Focus(other_);
    Dispatch();
    ASSERT_FALSE(grabbed());
    Move(2300, 400);
    Right(false);
    Dispatch();
    int x = 0, y = 0;
    Where(&x, &y);
    EXPECT_EQ(x, 2300);
    EXPECT_EQ(y, 400);
}

TEST_F(MouseGrabSdlTest, FocusLossDuringANativeLockLeavesThePointerAtTheCentre) {
    client_.lock.center = true;
    Dispatch();
    ASSERT_TRUE(grab_->shown().centered);
    for (int i = 0; i < 10; ++i) Nudge(60, 45);
    Dispatch();
    other_ = XCreateSimpleWindow(display_, DefaultRootWindow(display_), 2000, 100, 600, 600, 0, 0, 0);
    XMapWindow(display_, other_);
    XSync(display_, False);
    Focus(other_);
    Dispatch();
    ASSERT_FALSE(grabbed());
    int x = 0, y = 0;
    Where(&x, &y);
    EXPECT_NEAR(x, kWindowX + kWidth / 2, 1);
    EXPECT_NEAR(y, kWindowY + kHeight / 2, 1);
}

TEST_F(MouseGrabSdlTest, AVisibleDragCursorStaysWhereItWasPressedAndStillTurns) {
    ShowCursorWhileGrabbed();
    Drag();
    ASSERT_EQ(grab_->shown().cursor, CursorShape::kArrow);
    int x = 0, y = 0;
    Where(&x, &y);
    EXPECT_NEAR(x, 300, 1);
    EXPECT_NEAR(y, 200, 1);
    EXPECT_NEAR(turned_x_, 400.0F, 1.0F) << "holding the pointer adds no motion";
    EXPECT_NEAR(turned_y_, 150.0F, 1.0F);
}

// The X server draws every move it makes, so a pointer put back once a frame is seen jumping.
TEST_F(MouseGrabSdlTest, AVisibleHeldCursorDoesNotMoveBetweenFrames) {
    // Earlier tests can end with the right button still down.
    Right(false);
    Dispatch();
    ShowCursorWhileGrabbed();
    Drag();
    for (int i = 0; i < 10; ++i) {
        Nudge(40, 15);
        int x = 0, y = 0;
        Where(&x, &y);
        ASSERT_NEAR(x, 300, 1) << "after nudge " << i;
        ASSERT_NEAR(y, 200, 1) << "after nudge " << i;
    }
    Dispatch();
    EXPECT_NEAR(turned_x_, 800.0F, 1.0F) << "the held pointer still turns the camera";
    EXPECT_NEAR(turned_y_, 300.0F, 1.0F);
    Right(false);
    client_.lock.current_position = false;
    Dispatch();
    ASSERT_FALSE(grabbed());
    Nudge(50, 0);
    int x = 0, y = 0;
    Where(&x, &y);
    EXPECT_NEAR(x, 350, 1) << "a released pointer moves freely again";
}

TEST_F(MouseGrabSdlTest, ANativeLockHoldsThePointerAtTheCentre) {
    client_.lock.center = true;
    Dispatch();
    ASSERT_TRUE(grab_->shown().centered);
    for (int i = 0; i < 5; ++i) Nudge(30, 30);
    Dispatch();
    client_.lock.center = false;
    Dispatch(80);
    ASSERT_FALSE(grabbed());
    int x = 0, y = 0;
    Where(&x, &y);
    EXPECT_NEAR(x, kWindowX + kWidth / 2, 1);
    EXPECT_NEAR(y, kWindowY + kHeight / 2, 1);
}

// KWin applies an unlock with the window's pending commit but a warp at once, so a centre warp right after an
// unlock can be dropped. On Wayland the pointer is locked again only once the unlock has had time to land.
class WaylandMouseGrabSdlTest : public MouseGrabSdlTest {
protected:
    void SetUp() override {
        MouseGrabSdlTest::SetUp();
        if (IsSkipped() || HasFatalFailure()) return;
        // Earlier tests can end with the right button still down.
        Right(false);
        Dispatch();
        grab_.reset();
        mouse_ = std::make_unique<SdlMouse>(window_, true);
        grab_ = std::make_unique<MouseGrab>(*mouse_, GrabClock{&Frames, &Millis});
        ASSERT_TRUE(grab_->AttachLockQuery(&Pans::Query, &client_));
        grab_->SetInGame(true);
        grab_->FocusGained();
        Dispatch();
    }

    void TearDown() override {
        if (display_ != nullptr) Right(false);
        MouseGrabSdlTest::TearDown();
    }

    void ExpectLockedAtTheCentre() {
        Dispatch(40);
        EXPECT_TRUE(SDL_GetWindowRelativeMouseMode(window_));
        int x = 0, y = 0;
        Where(&x, &y);
        EXPECT_NEAR(x, kWindowX + kWidth / 2, 1);
        EXPECT_NEAR(y, kWindowY + kHeight / 2, 1);
    }
};

TEST_F(WaylandMouseGrabSdlTest, ShiftLockDuringADragLocksAgainOnlyOnceTheOldLockLifts) {
    Drag();
    ASSERT_TRUE(SDL_GetWindowRelativeMouseMode(window_));
    client_.lock.current_position = false;
    client_.lock.center = true;
    Dispatch(1);
    ASSERT_TRUE(grab_->shown().centered);
    EXPECT_FALSE(SDL_GetWindowRelativeMouseMode(window_));
    ExpectLockedAtTheCentre();
}

TEST_F(WaylandMouseGrabSdlTest, ShiftLockRightAfterADragLocksAgainOnlyOnceTheOldLockLifts) {
    Drag();
    client_.lock.current_position = false;
    Right(false);
    Dispatch(1);
    ASSERT_FALSE(grabbed());
    client_.lock.center = true;
    Dispatch(1);
    ASSERT_TRUE(grab_->shown().centered);
    EXPECT_FALSE(SDL_GetWindowRelativeMouseMode(window_));
    ExpectLockedAtTheCentre();
}

// Stands in for the swapchain: records whether the pointer was still free when the GPU was waited for.
struct SettleLog {
    SDL_Window* window = nullptr;
    int calls = 0;
    bool locked_at_call = false;
};

bool LogSettle(void* context, std::uint64_t) {
    auto* log = static_cast<SettleLog*>(context);
    ++log->calls;
    log->locked_at_call = SDL_GetWindowRelativeMouseMode(log->window);
    return true;
}

TEST_F(WaylandMouseGrabSdlTest, ACentreLockAfterADragWaitsForTheGpuBeforeLocking) {
    SettleLog log{window_};
    graphics::WindowSurfaceCommits().SetSettler(&LogSettle, &log);
    Drag();
    client_.lock.current_position = false;
    client_.lock.center = true;
    ExpectLockedAtTheCentre();
    graphics::WindowSurfaceCommits().ClearSettler(&log);
    EXPECT_EQ(log.calls, 1);
    EXPECT_FALSE(log.locked_at_call);
}

// First person after the Esc menu: the pointer moves on until the lock takes hold, which queued frames put off.
TEST_F(WaylandMouseGrabSdlTest, ACentreLockFromAFreeCursorWaitsForTheGpuBeforeLocking) {
    SettleLog log{window_};
    graphics::WindowSurfaceCommits().SetSettler(&LogSettle, &log);
    client_.lock.center = true;
    ExpectLockedAtTheCentre();
    graphics::WindowSurfaceCommits().ClearSettler(&log);
    EXPECT_EQ(log.calls, 1);
    EXPECT_FALSE(log.locked_at_call);
}

TEST_F(WaylandMouseGrabSdlTest, ShiftLockFromAFreeCursorLocksAtOnce) {
    client_.lock.center = true;
    Dispatch(1);
    ASSERT_TRUE(grab_->shown().centered);
    EXPECT_TRUE(SDL_GetWindowRelativeMouseMode(window_));
}

TEST_F(WaylandMouseGrabSdlTest, RepeatingACentreLockKeepsItLocked) {
    client_.lock.center = true;
    Dispatch(1);
    ASSERT_TRUE(SDL_GetWindowRelativeMouseMode(window_));
    MouseOrder repeat;
    repeat.relative = true;
    repeat.center = true;
    repeat.cursor = CursorShape::kHidden;
    repeat.recentre = true;
    ASSERT_TRUE(mouse_->Apply(repeat));
    EXPECT_TRUE(SDL_GetWindowRelativeMouseMode(window_));
}

}
}
