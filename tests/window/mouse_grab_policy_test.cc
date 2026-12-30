// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <random>

#include "fake_mouse.h"
#include "window/mouse_grab.h"

namespace nightcap::window {
namespace {

using testing::MouseRig;
using testing::Picture;

void Lock(MouseRig& rig) {
    rig.grab.FocusGained();
    rig.client.lock.center = true;
    rig.grab.Tick();
    rig.client.lock.center = false;
}

TEST(GrabPolicyTest, PlansAreDataAndOnlySettlingChangesWhatIsShown) {
    GrabPolicy policy;
    const GrabContext context{false, 0, 10, WindowPoint{30, 40}, WindowSize{100, 100}};
    const GrabPlan plan = policy.Plan(GrabEvent{GrabCause::kFocusGained, MouseLock{true, false}, {}}, context);
    ASSERT_TRUE(plan.order.has_value());
    EXPECT_TRUE(plan.order->relative && plan.order->center);
    EXPECT_EQ(plan.order->anchor, (WindowPoint{30, 40}));
    EXPECT_FALSE(policy.shown().grabbed);
    policy.Settle(plan, false);
    EXPECT_FALSE(policy.shown().grabbed);
    EXPECT_FALSE(policy.TakeRecenter());
    const GrabPlan again = policy.Plan(GrabEvent{GrabCause::kTick, MouseLock{true, false}, {}}, context);
    const GrabNotes notes = policy.Settle(again, true);
    EXPECT_TRUE(notes.grab_started);
    EXPECT_TRUE(policy.shown().centered);
    EXPECT_TRUE(policy.TakeRecenter());
    EXPECT_FALSE(policy.Plan(GrabEvent{GrabCause::kTick, MouseLock{true, false}, {}}, context).order.has_value());
}

TEST(GrabPolicyTest, ALockWaitsForThePointerToBeInsideTheWindow) {
    GrabPolicy policy;
    const GrabContext outside{true, 0, 10, WindowPoint{50, 0}, WindowSize{100, 100}, false};
    const GrabPlan waiting = policy.Plan(GrabEvent{GrabCause::kFocusGained, MouseLock{true, false}, {}}, outside);
    EXPECT_FALSE(waiting.order.has_value());
    EXPECT_FALSE(policy.Plan(GrabEvent{GrabCause::kTick, MouseLock{true, false}, {}}, outside).order.has_value());
    EXPECT_FALSE(policy.shown().grabbed);
    const GrabContext inside{true, 1, 20, WindowPoint{50, 1}, WindowSize{100, 100}, true};
    const GrabPlan plan = policy.Plan(GrabEvent{GrabCause::kPointerEntered, MouseLock{true, false}, {}}, inside);
    ASSERT_TRUE(plan.order.has_value());
    EXPECT_TRUE(plan.order->relative && plan.order->center);
    policy.Settle(plan, true);
    EXPECT_TRUE(policy.shown().grabbed && policy.shown().centered);
    EXPECT_TRUE(policy.TakeRecenter());
}

TEST(GrabPolicyTest, PointerEnteringDuringACentreLockChangesNothing) {
    GrabPolicy policy;
    const GrabContext context{true, 0, 10, WindowPoint{50, 50}, WindowSize{100, 100}};
    policy.Settle(policy.Plan(GrabEvent{GrabCause::kFocusGained, MouseLock{true, false}, {}}, context), true);
    ASSERT_TRUE(policy.shown().centered);
    ASSERT_TRUE(policy.TakeRecenter());
    const GrabContext entered{true, 1, 20, WindowPoint{5, 90}, WindowSize{100, 100}};
    EXPECT_FALSE(
        policy.Plan(GrabEvent{GrabCause::kPointerEntered, MouseLock{true, false}, {}}, entered).order.has_value());
    EXPECT_FALSE(policy.TakeRecenter());
}

TEST(GrabPolicyTest, PointerEnteringWithoutACentreLockChangesNothing) {
    GrabPolicy policy;
    const GrabContext context{true, 0, 10, WindowPoint{30, 40}, WindowSize{100, 100}};
    policy.Settle(policy.Plan(GrabEvent{GrabCause::kFocusGained, MouseLock{false, false}, {}}, context), true);
    EXPECT_FALSE(
        policy.Plan(GrabEvent{GrabCause::kPointerEntered, MouseLock{false, false}, {}}, context).order.has_value());
    policy.Settle(policy.Plan(GrabEvent{GrabCause::kTick, MouseLock{false, true}, {}}, context), true);
    policy.Settle(policy.Plan(GrabEvent{GrabCause::kRightPress, std::nullopt, WindowPoint{30, 40}}, context), true);
    ASSERT_TRUE(policy.shown().grabbed);
    ASSERT_FALSE(policy.shown().centered);
    EXPECT_FALSE(
        policy.Plan(GrabEvent{GrabCause::kPointerEntered, MouseLock{false, true}, {}}, context).order.has_value());
}

TEST(GrabGraceTest, ABriefLockDropKeepsTheGrab) {
    MouseRig rig;
    Lock(rig);
    rig.grab.Tick();
    rig.clock.frames += 2;
    rig.clock.ms += 100;
    rig.grab.Tick();
    EXPECT_TRUE(rig.grabbed());
    rig.client.lock.center = true;
    rig.grab.Tick();
    rig.client.lock.center = false;
    rig.clock.frames += 2;
    rig.grab.Tick();
    EXPECT_TRUE(rig.grabbed()) << "the timer restarts when the lock returns";
}

TEST(GrabGraceTest, ThreePresentedFramesWithoutTheLockRelease) {
    MouseRig rig;
    Lock(rig);
    rig.grab.Tick();
    rig.clock.frames += 3;
    rig.grab.Tick();
    EXPECT_FALSE(rig.grabbed());
}

TEST(GrabGraceTest, AClientThatStopsPresentingReleasesAfterTheTimeLimit) {
    MouseRig rig;
    Lock(rig);
    rig.grab.Tick();
    rig.clock.ms += GrabPolicy::kUnlockGraceMs;
    rig.grab.Tick();
    EXPECT_FALSE(rig.grabbed());
}

TEST(GrabGraceTest, AFailedLockGrabGetsNoGrace) {
    MouseRig rig;
    rig.grab.FocusGained();
    rig.mouse.fail = true;
    rig.client.lock.center = true;
    rig.grab.Tick();
    rig.mouse.fail = false;
    rig.client.lock.center = false;
    rig.grab.Tick();
    EXPECT_FALSE(rig.grabbed());
}

TEST(GrabCursorTest, ShowsWhatRobloxReportsAndTheArrowWithoutAnAnswer) {
    MouseRig rig;
    rig.grab.FocusGained();
    EXPECT_EQ(rig.cursor(), CursorShape::kHidden) << "no report leaves the cursor to Roblox";
    rig.grab.ReportCursor(CursorShape::kText, nullptr);
    rig.grab.Tick();
    EXPECT_EQ(rig.cursor(), CursorShape::kText);
    const CursorImagePtr picture = Picture(7);
    rig.grab.ReportCursor(CursorShape::kCustom, picture);
    rig.grab.Tick();
    EXPECT_EQ(rig.cursor(), CursorShape::kCustom);
    EXPECT_EQ(rig.grab.shown().image, picture);
    rig.grab.ReportCursor(CursorShape::kCustom, nullptr);
    rig.grab.Tick();
    EXPECT_EQ(rig.cursor(), CursorShape::kHidden);
    rig.client.answers = false;
    rig.grab.Tick();
    EXPECT_EQ(rig.cursor(), CursorShape::kArrow);
    rig.grab.FocusLost();
    EXPECT_EQ(rig.cursor(), CursorShape::kArrow);
}

TEST(GrabCursorTest, AnIdleReportIsAppliedOnce) {
    MouseRig rig;
    rig.grab.FocusGained();
    rig.grab.ReportCursor(CursorShape::kPointer, nullptr);
    const std::size_t before = rig.mouse.orders.size();
    for (int i = 0; i < 1000; ++i) {
        rig.grab.ReportCursor(CursorShape::kPointer, nullptr);
        rig.grab.Tick();
    }
    EXPECT_EQ(rig.mouse.orders.size(), before + 1);
}

TEST(GrabCursorTest, XWaylandHidesTheCursorWhileGrabbed) {
    MouseRig rig;
    rig.grab.ReportCursor(CursorShape::kCustom, Picture(1));
    Lock(rig);
    EXPECT_EQ(rig.cursor(), CursorShape::kHidden);
}

TEST(GrabCursorTest, WaylandShowsTheCrosshairUnderALockAndKeepsTheDragCursor) {
    MouseRig rig(true);
    const CursorImagePtr crosshair = Picture(9);
    rig.grab.ReportCursor(CursorShape::kCustom, crosshair);
    Lock(rig);
    rig.client.lock.center = true;
    rig.clock.frames = GrabPolicy::kCentreSettleFrames;
    rig.grab.Tick();
    EXPECT_EQ(rig.cursor(), CursorShape::kCustom);
    EXPECT_EQ(rig.grab.shown().image, crosshair);

    MouseRig drag(true);
    drag.grab.SetInGame(true);
    drag.grab.ReportCursor(CursorShape::kPointer, nullptr);
    drag.grab.FocusGained();
    drag.grab.RightButton(true, WindowPoint{3, 4});
    drag.client.lock.current_position = true;
    drag.grab.Tick();
    ASSERT_TRUE(drag.grabbed());
    EXPECT_EQ(drag.cursor(), CursorShape::kPointer);
    drag.grab.ReportCursor(CursorShape::kHidden, nullptr);
    drag.grab.Tick();
    EXPECT_EQ(drag.cursor(), CursorShape::kPointer) << "the drag keeps the cursor it started with";
}

TEST(GrabCursorTest, WaylandDragTakesUpAPictureRobloxSetsWhileItHidesTheCursor) {
    MouseRig drag(true);
    drag.grab.SetInGame(true);
    drag.grab.ReportCursor(CursorShape::kArrow, nullptr);
    drag.grab.FocusGained();
    drag.grab.RightButton(true, WindowPoint{3, 4});
    drag.client.lock.current_position = true;
    drag.grab.Tick();
    ASSERT_TRUE(drag.grabbed());
    drag.grab.ReportCursor(CursorShape::kArrow, nullptr, true);
    drag.grab.Tick();
    ASSERT_EQ(drag.cursor(), CursorShape::kArrow);

    const CursorImagePtr crosshair = Picture(5);
    drag.grab.ReportCursor(CursorShape::kCustom, crosshair, true);
    drag.grab.Tick();
    EXPECT_TRUE(drag.grabbed());
    EXPECT_EQ(drag.cursor(), CursorShape::kCustom) << "a tool taken out mid-drag shows its cursor at once";
    EXPECT_EQ(drag.grab.shown().image, crosshair);

    drag.grab.ReportCursor(CursorShape::kArrow, nullptr);
    drag.grab.Tick();
    EXPECT_EQ(drag.cursor(), CursorShape::kArrow) << "putting it away mid-drag also shows";

    drag.grab.RightButton(false, WindowPoint{3, 4});
    drag.client.lock.current_position = false;
    drag.grab.Tick();
    EXPECT_FALSE(drag.grabbed());
    EXPECT_EQ(drag.cursor(), CursorShape::kArrow);

    MouseRig x11;
    x11.grab.SetInGame(true);
    x11.grab.FocusGained();
    x11.grab.RightButton(true, WindowPoint{3, 4});
    x11.client.lock.current_position = true;
    x11.grab.Tick();
    x11.grab.ReportCursor(CursorShape::kCustom, crosshair, true);
    x11.grab.Tick();
    EXPECT_EQ(x11.cursor(), CursorShape::kHidden) << "XWayland still hides the cursor while grabbed";
}

TEST(GrabHoldTest, AVisibleCursorIsHeldWhereTheDragStartedOrAtTheCentre) {
    MouseRig drag(true);
    drag.grab.SetInGame(true);
    drag.grab.ReportCursor(CursorShape::kArrow, nullptr);
    drag.grab.FocusGained();
    EXPECT_FALSE(drag.grab.HeldAt().has_value());
    drag.grab.RightButton(true, WindowPoint{3, 4});
    drag.client.lock.current_position = true;
    drag.grab.Tick();
    ASSERT_TRUE(drag.grabbed());
    EXPECT_EQ(drag.grab.HeldAt(), (WindowPoint{3, 4}));
    drag.grab.RightButton(false, WindowPoint{3, 4});
    drag.client.lock.current_position = false;
    drag.grab.Tick();
    EXPECT_FALSE(drag.grab.HeldAt().has_value());

    MouseRig lock(true);
    lock.grab.ReportCursor(CursorShape::kCustom, Picture(9));
    Lock(lock);
    EXPECT_FALSE(lock.grab.HeldAt().has_value()) << "the crosshair stays hidden while the centre settles";
    lock.client.lock.center = true;
    lock.clock.frames = GrabPolicy::kCentreSettleFrames;
    lock.grab.Tick();
    ASSERT_EQ(lock.cursor(), CursorShape::kCustom);
    EXPECT_EQ(lock.grab.HeldAt(), (WindowPoint{400, 300}));

    MouseRig hidden;
    hidden.grab.ReportCursor(CursorShape::kCustom, Picture(9));
    Lock(hidden);
    ASSERT_TRUE(hidden.grabbed());
    EXPECT_FALSE(hidden.grab.HeldAt().has_value()) << "a hidden cursor needs no holding";
}

TEST(GrabCentreTest, WaylandMarksOnlyTheHideWhileTheLockSettles) {
    MouseRig rig(true);
    rig.grab.ReportCursor(CursorShape::kArrow, nullptr);
    rig.grab.FocusGained();
    rig.client.lock.center = true;
    rig.grab.Tick();
    ASSERT_EQ(rig.mouse.last().cursor, CursorShape::kHidden);
    EXPECT_TRUE(rig.mouse.last().settling);
    rig.clock.frames = 1;
    rig.grab.Recentre();
    ASSERT_TRUE(rig.mouse.last().recentre);
    EXPECT_TRUE(rig.mouse.last().settling);
    rig.clock.frames = GrabPolicy::kCentreSettleFrames;
    rig.grab.Tick();
    ASSERT_EQ(rig.mouse.last().cursor, CursorShape::kArrow);
    EXPECT_FALSE(rig.mouse.last().settling);

    MouseRig hidden(true);
    hidden.grab.ReportCursor(CursorShape::kHidden, nullptr);
    hidden.grab.FocusGained();
    hidden.client.lock.center = true;
    hidden.grab.Tick();
    ASSERT_TRUE(hidden.centered());
    EXPECT_FALSE(hidden.mouse.last().settling) << "Roblox hides this one";
}

TEST(GrabCentreTest, WaylandOrdersTheCentreAgainOnEachFrameUntilTheLockHasSettled) {
    MouseRig rig(true);
    rig.grab.ReportCursor(CursorShape::kCustom, Picture(9));
    rig.grab.FocusGained();
    rig.client.lock.center = true;
    rig.grab.Tick();
    ASSERT_TRUE(rig.centered());
    ASSERT_FALSE(rig.mouse.last().recentre);
    ASSERT_TRUE(rig.grab.TakeRecenter());
    const auto repeats = [&rig] {
        std::size_t count = 0;
        for (const MouseOrder& order : rig.mouse.orders) count += order.recentre ? 1 : 0;
        return count;
    };
    rig.grab.Recentre();
    EXPECT_EQ(repeats(), 0U) << "one order per presented frame";
    for (std::uint64_t frame = 1; frame < GrabPolicy::kCentreSettleFrames; ++frame) {
        rig.clock.frames = frame;
        rig.grab.Tick();
        ASSERT_EQ(repeats(), frame - 1) << "only after the event queue is drained";
        rig.grab.Recentre();
        rig.grab.Recentre();
        ASSERT_EQ(repeats(), frame);
        EXPECT_TRUE(rig.mouse.last().relative && rig.mouse.last().center && rig.mouse.last().recentre);
        EXPECT_FALSE(rig.grab.TakeRecenter()) << "the client is told about the centre once";
    }
    rig.clock.frames += 5;
    rig.grab.Tick();
    rig.grab.Recentre();
    EXPECT_EQ(repeats(), GrabPolicy::kCentreSettleFrames - 1);
    EXPECT_TRUE(rig.centered());
}

TEST(GrabCentreTest, WaylandKeepsTheCrosshairHiddenUntilTheCentreHasHeld) {
    MouseRig rig(true);
    rig.grab.ReportCursor(CursorShape::kCustom, Picture(9));
    rig.grab.FocusGained();
    rig.client.lock.center = true;
    rig.grab.Tick();
    ASSERT_TRUE(rig.centered());
    EXPECT_EQ(rig.cursor(), CursorShape::kHidden);
    for (std::uint64_t frame = 1; frame < GrabPolicy::kCentreSettleFrames; ++frame) {
        rig.clock.frames = frame;
        rig.grab.Tick();
        rig.grab.Recentre();
        ASSERT_EQ(rig.cursor(), CursorShape::kHidden) << "frame " << frame;
        ASSERT_TRUE(rig.mouse.last().recentre) << "frame " << frame;
    }
    rig.clock.frames = GrabPolicy::kCentreSettleFrames;
    rig.grab.Tick();
    EXPECT_EQ(rig.cursor(), CursorShape::kCustom);
    const std::size_t shown = rig.mouse.orders.size();
    rig.grab.Recentre();
    rig.clock.frames += 1;
    rig.grab.Tick();
    rig.grab.Recentre();
    EXPECT_EQ(rig.mouse.orders.size(), shown) << "no centre orders once the crosshair shows";
    EXPECT_EQ(rig.cursor(), CursorShape::kCustom);
}

TEST(GrabCentreTest, WaylandShowsADesktopCursorAtTheCentreAndKeepsItThroughTheRelease) {
    MouseRig rig(true);
    rig.grab.ReportCursor(CursorShape::kArrow, nullptr);
    rig.grab.FocusGained();
    rig.client.lock.center = true;
    rig.grab.Tick();
    rig.clock.frames = GrabPolicy::kCentreSettleFrames;
    rig.grab.Tick();
    ASSERT_TRUE(rig.centered());
    EXPECT_EQ(rig.cursor(), CursorShape::kArrow);

    rig.client.lock.center = false;
    rig.clock.frames += GrabPolicy::kUnlockGraceFrames + 1;
    rig.clock.ms += GrabPolicy::kUnlockGraceMs + 1;
    rig.grab.Tick();
    rig.clock.frames += GrabPolicy::kUnlockGraceFrames + 1;
    rig.clock.ms += GrabPolicy::kUnlockGraceMs + 1;
    rig.grab.Tick();
    ASSERT_FALSE(rig.grabbed());
    EXPECT_EQ(rig.cursor(), CursorShape::kArrow);
}

TEST(GrabCentreTest, AHiddenCursorNeedsNoSecondOrder) {
    MouseRig x11;
    x11.grab.ReportCursor(CursorShape::kCustom, Picture(9));
    Lock(x11);
    MouseRig hidden(true);
    Lock(hidden);
    for (MouseRig* rig : {&x11, &hidden}) {
        rig->client.lock.center = true;
        const std::size_t before = rig->mouse.orders.size();
        rig->clock.frames = 3;
        rig->grab.Recentre();
        EXPECT_EQ(rig->mouse.orders.size(), before);
    }
}

TEST(GrabCentreTest, AResizeUnderALockCentresAgainAndTellsTheClient) {
    for (const bool wayland : {false, true}) {
        MouseRig rig(wayland);
        rig.grab.FocusGained();
        rig.client.lock.center = true;
        rig.grab.Tick();
        ASSERT_TRUE(rig.centered());
        ASSERT_TRUE(rig.grab.TakeRecenter());
        const std::size_t before = rig.mouse.orders.size();
        rig.mouse.size = WindowSize{400, 300};
        rig.grab.Recentre();
        ASSERT_EQ(rig.mouse.orders.size(), before + 1);
        EXPECT_TRUE(rig.mouse.last().relative && rig.mouse.last().center && rig.mouse.last().recentre);
        EXPECT_TRUE(rig.grab.TakeRecenter());
        rig.grab.Recentre();
        EXPECT_EQ(rig.mouse.orders.size(), before + 1);
        EXPECT_FALSE(rig.grab.TakeRecenter());
    }
}

TEST(GrabCentreTest, AFailedRepeatReleasesTheGrab) {
    MouseRig rig(true);
    rig.grab.ReportCursor(CursorShape::kCustom, Picture(9));
    rig.grab.FocusGained();
    rig.client.lock.center = true;
    rig.grab.Tick();
    rig.mouse.fail = true;
    rig.clock.frames = 1;
    EXPECT_FALSE(rig.grab.Recentre());
    EXPECT_FALSE(rig.grabbed());
    EXPECT_FALSE(rig.mouse.last().relative);
}

TEST(GrabRestoreTest, LeavingACentredLockRestoresToTheCentreAndAnnouncesIt) {
    MouseRig rig;
    Lock(rig);
    rig.grab.Tick();
    rig.clock.frames += 5;
    rig.grab.Tick();
    ASSERT_FALSE(rig.grabbed());
    ASSERT_TRUE(rig.mouse.last().restore.has_value());
    EXPECT_EQ(*rig.mouse.last().restore, (WindowPoint{400, 300}));
    EXPECT_TRUE(rig.mouse.last().announce_restore);
}

TEST(GrabRestoreTest, AnchorsOutsideTheWindowAreClamped) {
    MouseRig rig;
    rig.mouse.pointer = WindowPoint{-40, 9000};
    Lock(rig);
    ASSERT_TRUE(rig.grabbed());
    ASSERT_TRUE(rig.mouse.last().anchor.has_value());
    EXPECT_EQ(*rig.mouse.last().anchor, (WindowPoint{0, 599}));
}

bool Inside(const std::optional<WindowPoint>& at, const WindowSize& size) {
    return !at || (at->x >= 0 && at->y >= 0 && at->x < size.width && at->y < size.height);
}

TEST(GrabPropertyTest, RandomEventSequencesKeepTheInvariants) {
    for (std::uint32_t seed = 1; seed <= 200; ++seed) {
        std::mt19937 random(seed);
        MouseRig rig(seed % 2 == 0);
        std::uniform_int_distribution<int> pick(0, 11);
        std::uniform_real_distribution<float> coordinate(-200.0F, 1200.0F);
        for (int step = 0; step < 300; ++step) {
            const std::size_t before = rig.mouse.orders.size();
            const bool was_grabbed = rig.grabbed();
            bool focus_lost = false;
            switch (pick(random)) {
            case 0: rig.grab.FocusGained(); break;
            case 1:
                rig.grab.FocusLost();
                focus_lost = true;
                break;
            case 2: rig.grab.RightButton(true, WindowPoint{coordinate(random), coordinate(random)}); break;
            case 3: rig.grab.RightButton(false, WindowPoint{}); break;
            case 4: rig.client.lock.center = !rig.client.lock.center; break;
            case 5: rig.client.lock.current_position = !rig.client.lock.current_position; break;
            case 6: rig.client.answers = !rig.client.answers; break;
            case 7: rig.grab.SetInGame(random() % 2 == 0); break;
            case 8: rig.mouse.fail = random() % 8 == 0; break;
            case 9: rig.mouse.pointer = WindowPoint{coordinate(random), coordinate(random)}; break;
            case 10: rig.grab.ReportCursor(static_cast<CursorShape>(random() % 5), Picture(3)); break;
            default: rig.clock.frames += random() % 3, rig.clock.ms += random() % 200; break;
            }
            rig.grab.Tick();
            if (focus_lost) {
                ASSERT_FALSE(rig.grabbed()) << "seed " << seed << " step " << step;
                for (std::size_t i = before; i < rig.mouse.orders.size(); ++i) {
                    ASSERT_FALSE(rig.mouse.orders[i].restore.has_value()) << "seed " << seed;
                }
            }
            for (std::size_t i = before; i < rig.mouse.orders.size(); ++i) {
                const MouseOrder& order = rig.mouse.orders[i];
                ASSERT_TRUE(Inside(order.anchor, rig.mouse.size)) << "seed " << seed << " step " << step;
                ASSERT_TRUE(Inside(order.restore, rig.mouse.size)) << "seed " << seed << " step " << step;
                ASSERT_TRUE(order.relative || !order.center);
            }
            if (was_grabbed && !rig.grabbed() && rig.grab.focused()) {
                bool restored = false;
                for (std::size_t i = before; i < rig.mouse.orders.size(); ++i) {
                    restored = restored || rig.mouse.orders[i].restore.has_value();
                }
                ASSERT_TRUE(restored) << "seed " << seed << " step " << step;
            }
            ASSERT_TRUE(rig.grabbed() || !rig.centered());
        }
    }
}

}
}
