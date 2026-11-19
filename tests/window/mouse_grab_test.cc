// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "window/mouse_grab.h"

#include <gtest/gtest.h>

#include "fake_mouse.h"

namespace nightcap::window {
namespace {

using testing::MouseRig;

class MouseGrabTest : public ::testing::Test {
 protected:
  void Focus() { ASSERT_TRUE(rig.grab.FocusGained(false)); }
  void StartPan() {
    rig.grab.SetInGame(true);
    Focus();
    rig.grab.RightButton(true, false, WindowPoint{120, 80});
    rig.client.lock.current_position = true;
    rig.grab.Tick(false);
  }

  MouseRig rig;
};

TEST_F(MouseGrabTest, FollowsNativeMouseLockState) {
  Focus();
  EXPECT_FALSE(rig.grabbed());
  rig.client.lock.center = true;
  ASSERT_TRUE(rig.grab.Tick(false));
  EXPECT_TRUE(rig.grabbed());
  EXPECT_TRUE(rig.centered());
  EXPECT_EQ(rig.cursor(), CursorShape::kHidden);
  rig.client.lock.center = false;
  for (int i = 0; i < 4; ++i, ++rig.clock.frames) rig.grab.Tick(false);
  EXPECT_FALSE(rig.grabbed());
}

TEST_F(MouseGrabTest, TypingKeepsANativeLockButUnfocusedTicksNeverGrab) {
  rig.client.lock.center = true;
  rig.grab.Tick(true);
  EXPECT_FALSE(rig.grabbed());
  ASSERT_TRUE(rig.grab.FocusGained(true));
  EXPECT_TRUE(rig.grabbed());
  rig.grab.Tick(true);
  EXPECT_TRUE(rig.grabbed());
}

TEST_F(MouseGrabTest, AFailedGrabFallsBackToTheReleasedArrow) {
  Focus();
  rig.mouse.orders.clear();
  rig.mouse.fail = true;
  rig.client.lock.center = true;
  EXPECT_FALSE(rig.grab.Tick(false));
  EXPECT_FALSE(rig.grabbed());
  EXPECT_EQ(rig.cursor(), CursorShape::kArrow);
  ASSERT_EQ(rig.mouse.orders.size(), 2U);
  EXPECT_FALSE(rig.mouse.last().relative);
}

TEST_F(MouseGrabTest, ADetachedQueryCanBeReplacedAndLeavesTheArrow) {
  rig.grab.DetachLockQuery();
  testing::FakeClient other;
  other.lock.center = true;
  EXPECT_TRUE(rig.grab.AttachLockQuery(&testing::FakeClient::Query, &other));
  EXPECT_FALSE(rig.grab.AttachLockQuery(&testing::FakeClient::Query, &rig.client));
  Focus();
  EXPECT_TRUE(rig.grabbed());
  rig.grab.DetachLockQuery();
  rig.grab.Tick(false);
  EXPECT_EQ(rig.cursor(), CursorShape::kArrow);
}

TEST_F(MouseGrabTest, RightDragGrabsOnlyInGame) {
  Focus();
  rig.grab.RightButton(true, false, WindowPoint{10, 10});
  rig.client.lock.current_position = true;
  rig.grab.Tick(false);
  EXPECT_FALSE(rig.grabbed());
  rig.grab.SetInGame(true);
  rig.grab.Tick(false);
  EXPECT_TRUE(rig.grabbed());
  EXPECT_FALSE(rig.centered());
  rig.grab.SetInGame(false);
  rig.grab.Tick(false);
  EXPECT_FALSE(rig.grabbed());
}

TEST_F(MouseGrabTest, RightDragOverUiThatRobloxKeepsDoesNotGrab) {
  rig.grab.SetInGame(true);
  Focus();
  rig.grab.RightButton(true, false, WindowPoint{10, 10});
  rig.grab.Tick(false);
  EXPECT_FALSE(rig.grabbed());
}

TEST_F(MouseGrabTest, ThePanLatchHoldsThroughLockDropsUntilRelease) {
  StartPan();
  ASSERT_TRUE(rig.grabbed());
  rig.client.lock.current_position = false;
  rig.grab.Tick(false);
  EXPECT_TRUE(rig.grabbed());
  rig.grab.RightButton(false, false, WindowPoint{});
  EXPECT_FALSE(rig.grabbed());
  ASSERT_TRUE(rig.mouse.last().restore.has_value());
  EXPECT_EQ(*rig.mouse.last().restore, (WindowPoint{120, 80}));
}

TEST_F(MouseGrabTest, AFailedQueryGrabsTheDragAtOnceUntilItAnswersAgain) {
  rig.grab.SetInGame(true);
  Focus();
  rig.client.answers = false;
  rig.grab.Tick(false);
  rig.grab.RightButton(true, false, WindowPoint{50, 60});
  EXPECT_TRUE(rig.grabbed());
  ASSERT_TRUE(rig.mouse.last().anchor.has_value());
  EXPECT_EQ(*rig.mouse.last().anchor, (WindowPoint{50, 60}));
  rig.client.answers = true;
  rig.grab.Tick(false);
  EXPECT_FALSE(rig.grabbed());
}

TEST_F(MouseGrabTest, TypingSuppressesTheDragFallbackAndItsLatch) {
  rig.grab.SetInGame(true);
  Focus();
  rig.grab.RightButton(true, true, WindowPoint{1, 1});
  rig.client.lock.current_position = true;
  rig.grab.Tick(true);
  EXPECT_FALSE(rig.grabbed());
  rig.client.lock.current_position = false;
  rig.grab.Tick(false);
  EXPECT_FALSE(rig.grabbed());
}

TEST_F(MouseGrabTest, AGrabThatStartsAfterThePressStillAnchorsAtThePress) {
  StartPan();
  ASSERT_TRUE(rig.grabbed());
  ASSERT_TRUE(rig.mouse.last().anchor.has_value());
  EXPECT_EQ(*rig.mouse.last().anchor, (WindowPoint{120, 80}));
}

TEST_F(MouseGrabTest, ANativeLockAnchorsWhereThePointerIsNotAtTheEarlierPress) {
  Focus();
  rig.grab.RightButton(true, false, WindowPoint{5, 5});
  rig.client.lock.center = true;
  rig.grab.Tick(false);
  ASSERT_TRUE(rig.mouse.last().anchor.has_value());
  EXPECT_EQ(*rig.mouse.last().anchor, (WindowPoint{300, 200}));
}

TEST_F(MouseGrabTest, OnlyFocusLossSkipsThePointerRestore) {
  StartPan();
  rig.grab.FocusLost();
  EXPECT_FALSE(rig.grabbed());
  EXPECT_FALSE(rig.mouse.last().restore.has_value());
  EXPECT_EQ(rig.cursor(), CursorShape::kArrow);
}

TEST_F(MouseGrabTest, FocusLossClearsThePanLatchSoARefocusingClickDoesNotGrab) {
  StartPan();
  rig.client.lock.current_position = false;
  rig.grab.Tick(false);
  ASSERT_TRUE(rig.grabbed());
  rig.grab.FocusLost();
  rig.grab.RightButton(true, false, WindowPoint{30, 30});
  EXPECT_FALSE(rig.grabbed());
  rig.grab.Tick(false);
  EXPECT_FALSE(rig.grabbed());
}

TEST_F(MouseGrabTest, ButtonEventsUseTheirOwnStateWithoutAskingTheClient) {
  rig.grab.SetInGame(true);
  Focus();
  const int queries = rig.client.queries;
  rig.client.lock.current_position = true;
  rig.grab.RightButton(true, false, WindowPoint{40, 40});
  EXPECT_EQ(rig.client.queries, queries);
  EXPECT_FALSE(rig.grabbed()) << "the client has not seen the press yet";
  rig.grab.Tick(false);
  EXPECT_TRUE(rig.grabbed());
  rig.grab.RightButton(false, false, WindowPoint{40, 40});
  EXPECT_FALSE(rig.grabbed()) << "the release is in the event even though the client still pans";
  EXPECT_EQ(rig.client.queries, queries + 1);
}

TEST_F(MouseGrabTest, CurrentPositionWithoutTheRightButtonDoesNotGrab) {
  rig.grab.SetInGame(true);
  Focus();
  rig.client.lock.current_position = true;
  rig.grab.Tick(false);
  EXPECT_FALSE(rig.grabbed());
}

TEST_F(MouseGrabTest, ReleaseMotionIsTakenOnceByTheFirstLaterMovingEvent) {
  StartPan();
  rig.clock.ms = 2000;
  rig.grab.RightButton(false, false, WindowPoint{});
  EXPECT_FALSE(rig.grab.TakeReleaseMotion(1999, true));
  EXPECT_FALSE(rig.grab.TakeReleaseMotion(2001, false));
  EXPECT_TRUE(rig.grab.TakeReleaseMotion(2001, true));
  EXPECT_FALSE(rig.grab.TakeReleaseMotion(2002, true));
  StartPan();
  EXPECT_FALSE(rig.grab.TakeReleaseMotion(3000, true));
}

TEST_F(MouseGrabTest, CentringRaisesOneRecenter) {
  Focus();
  EXPECT_FALSE(rig.grab.TakeRecenter());
  rig.client.lock.center = true;
  rig.grab.Tick(false);
  EXPECT_TRUE(rig.grab.TakeRecenter());
  EXPECT_FALSE(rig.grab.TakeRecenter());
}

}
}
