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
  rig.grab.FocusGained(false);
  rig.client.lock.center = true;
  rig.grab.Tick(false);
  rig.client.lock.center = false;
}

TEST(GrabPolicyTest, PlansAreDataAndOnlySettlingChangesWhatIsShown) {
  GrabPolicy policy;
  const GrabContext context{false, false, 0, 10, WindowPoint{30, 40}, WindowSize{100, 100}};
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

TEST(GrabGraceTest, ABriefLockDropKeepsTheGrab) {
  MouseRig rig;
  Lock(rig);
  rig.grab.Tick(false);
  rig.clock.frames += 2;
  rig.clock.ms += 100;
  rig.grab.Tick(false);
  EXPECT_TRUE(rig.grabbed());
  rig.client.lock.center = true;
  rig.grab.Tick(false);
  rig.client.lock.center = false;
  rig.clock.frames += 2;
  rig.grab.Tick(false);
  EXPECT_TRUE(rig.grabbed()) << "the timer restarts when the lock returns";
}

TEST(GrabGraceTest, ThreePresentedFramesWithoutTheLockRelease) {
  MouseRig rig;
  Lock(rig);
  rig.grab.Tick(false);
  rig.clock.frames += 3;
  rig.grab.Tick(false);
  EXPECT_FALSE(rig.grabbed());
}

TEST(GrabGraceTest, AClientThatStopsPresentingReleasesAfterTheTimeLimit) {
  MouseRig rig;
  Lock(rig);
  rig.grab.Tick(false);
  rig.clock.ms += GrabPolicy::kUnlockGraceMs;
  rig.grab.Tick(false);
  EXPECT_FALSE(rig.grabbed());
}

TEST(GrabGraceTest, AFailedLockGrabGetsNoGrace) {
  MouseRig rig;
  rig.grab.FocusGained(false);
  rig.mouse.fail = true;
  rig.client.lock.center = true;
  rig.grab.Tick(false);
  rig.mouse.fail = false;
  rig.client.lock.center = false;
  rig.grab.Tick(false);
  EXPECT_FALSE(rig.grabbed());
}

TEST(GrabCursorTest, ShowsWhatRobloxReportsAndTheArrowWithoutAnAnswer) {
  MouseRig rig;
  rig.grab.FocusGained(false);
  EXPECT_EQ(rig.cursor(), CursorShape::kHidden) << "no report leaves the cursor to Roblox";
  rig.grab.ReportCursor(CursorShape::kText, nullptr);
  rig.grab.Tick(false);
  EXPECT_EQ(rig.cursor(), CursorShape::kText);
  const CursorImagePtr picture = Picture(7);
  rig.grab.ReportCursor(CursorShape::kCustom, picture);
  rig.grab.Tick(false);
  EXPECT_EQ(rig.cursor(), CursorShape::kCustom);
  EXPECT_EQ(rig.grab.shown().image, picture);
  rig.grab.ReportCursor(CursorShape::kCustom, nullptr);
  rig.grab.Tick(false);
  EXPECT_EQ(rig.cursor(), CursorShape::kHidden);
  rig.client.answers = false;
  rig.grab.Tick(false);
  EXPECT_EQ(rig.cursor(), CursorShape::kArrow);
  rig.grab.FocusLost();
  EXPECT_EQ(rig.cursor(), CursorShape::kArrow);
}

TEST(GrabCursorTest, AnIdleReportIsAppliedOnce) {
  MouseRig rig;
  rig.grab.FocusGained(false);
  rig.grab.ReportCursor(CursorShape::kPointer, nullptr);
  const std::size_t before = rig.mouse.orders.size();
  for (int i = 0; i < 1000; ++i) {
    rig.grab.ReportCursor(CursorShape::kPointer, nullptr);
    rig.grab.Tick(false);
  }
  EXPECT_EQ(rig.mouse.orders.size(), before + 1);
}

TEST(GrabCursorTest, X11HidesTheCursorWhileGrabbed) {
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
  EXPECT_EQ(rig.cursor(), CursorShape::kCustom);
  EXPECT_EQ(rig.grab.shown().image, crosshair);

  MouseRig drag(true);
  drag.grab.SetInGame(true);
  drag.grab.ReportCursor(CursorShape::kPointer, nullptr);
  drag.grab.FocusGained(false);
  drag.grab.RightButton(true, false, WindowPoint{3, 4});
  drag.client.lock.current_position = true;
  drag.grab.Tick(false);
  ASSERT_TRUE(drag.grabbed());
  EXPECT_EQ(drag.cursor(), CursorShape::kPointer);
  drag.grab.ReportCursor(CursorShape::kHidden, nullptr);
  drag.grab.Tick(false);
  EXPECT_EQ(drag.cursor(), CursorShape::kPointer) << "the drag keeps the cursor it started with";
}

TEST(GrabRestoreTest, LeavingACentredLockRestoresToTheCentreAndAnnouncesIt) {
  MouseRig rig;
  Lock(rig);
  rig.grab.Tick(false);
  rig.clock.frames += 5;
  rig.grab.Tick(false);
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
      const bool typing = random() % 4 == 0;
      bool focus_lost = false;
      switch (pick(random)) {
        case 0: rig.grab.FocusGained(typing); break;
        case 1: rig.grab.FocusLost(); focus_lost = true; break;
        case 2: rig.grab.RightButton(true, typing, WindowPoint{coordinate(random), coordinate(random)}); break;
        case 3: rig.grab.RightButton(false, typing, WindowPoint{}); break;
        case 4: rig.client.lock.center = !rig.client.lock.center; break;
        case 5: rig.client.lock.current_position = !rig.client.lock.current_position; break;
        case 6: rig.client.answers = !rig.client.answers; break;
        case 7: rig.grab.SetInGame(random() % 2 == 0); break;
        case 8: rig.mouse.fail = random() % 8 == 0; break;
        case 9: rig.mouse.pointer = WindowPoint{coordinate(random), coordinate(random)}; break;
        case 10: rig.grab.ReportCursor(static_cast<CursorShape>(random() % 5), Picture(3)); break;
        default: rig.clock.frames += random() % 3, rig.clock.ms += random() % 200; break;
      }
      rig.grab.Tick(typing);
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
