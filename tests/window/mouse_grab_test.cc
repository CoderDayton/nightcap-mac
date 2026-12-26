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
    void Focus() { ASSERT_TRUE(rig.grab.FocusGained()); }
    void StartPan() {
        rig.grab.SetInGame(true);
        Focus();
        rig.grab.RightButton(true, WindowPoint{120, 80});
        rig.client.lock.current_position = true;
        rig.grab.Tick();
    }

    MouseRig rig;
};

TEST_F(MouseGrabTest, FollowsNativeMouseLockState) {
    Focus();
    EXPECT_FALSE(rig.grabbed());
    rig.client.lock.center = true;
    ASSERT_TRUE(rig.grab.Tick());
    EXPECT_TRUE(rig.grabbed());
    EXPECT_TRUE(rig.centered());
    EXPECT_EQ(rig.cursor(), CursorShape::kHidden);
    rig.client.lock.center = false;
    for (int i = 0; i < 4; ++i, ++rig.clock.frames) rig.grab.Tick();
    EXPECT_FALSE(rig.grabbed());
}

TEST_F(MouseGrabTest, ALockTheDeviceCanNoLongerHoldIsReleased) {
    Focus();
    rig.client.lock.center = true;
    ASSERT_TRUE(rig.grab.Tick());
    ASSERT_TRUE(rig.grabbed());
    rig.mouse.hold_fails = true;
    rig.grab.Pin();
    EXPECT_FALSE(rig.grabbed());
    EXPECT_FALSE(rig.centered());
}

TEST_F(MouseGrabTest, UnfocusedTicksNeverGrab) {
    rig.client.lock.center = true;
    rig.grab.Tick();
    EXPECT_FALSE(rig.grabbed());
    ASSERT_TRUE(rig.grab.FocusGained());
    EXPECT_TRUE(rig.grabbed());
}

TEST_F(MouseGrabTest, AFailedGrabFallsBackToTheReleasedArrow) {
    Focus();
    rig.mouse.orders.clear();
    rig.mouse.fail = true;
    rig.client.lock.center = true;
    EXPECT_FALSE(rig.grab.Tick());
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
    rig.grab.Tick();
    EXPECT_EQ(rig.cursor(), CursorShape::kArrow);
}

TEST_F(MouseGrabTest, RightDragGrabsOnlyInGame) {
    Focus();
    rig.grab.RightButton(true, WindowPoint{10, 10});
    rig.client.lock.current_position = true;
    rig.grab.Tick();
    EXPECT_FALSE(rig.grabbed());
    rig.grab.SetInGame(true);
    rig.grab.Tick();
    EXPECT_TRUE(rig.grabbed());
    EXPECT_FALSE(rig.centered());
    rig.grab.SetInGame(false);
    rig.grab.Tick();
    EXPECT_FALSE(rig.grabbed());
}

TEST_F(MouseGrabTest, RightDragOverUiThatRobloxKeepsDoesNotGrab) {
    rig.grab.SetInGame(true);
    Focus();
    rig.grab.RightButton(true, WindowPoint{10, 10});
    rig.grab.Tick();
    EXPECT_FALSE(rig.grabbed());
}

TEST_F(MouseGrabTest, ThePanLatchHoldsThroughLockDropsUntilRelease) {
    StartPan();
    ASSERT_TRUE(rig.grabbed());
    rig.client.lock.current_position = false;
    rig.grab.Tick();
    EXPECT_TRUE(rig.grabbed());
    rig.grab.RightButton(false, WindowPoint{});
    EXPECT_FALSE(rig.grabbed());
    ASSERT_TRUE(rig.mouse.last().restore.has_value());
    EXPECT_EQ(*rig.mouse.last().restore, (WindowPoint{120, 80}));
}

TEST_F(MouseGrabTest, AFailedQueryGrabsTheDragAtOnceUntilItAnswersAgain) {
    rig.grab.SetInGame(true);
    Focus();
    rig.client.answers = false;
    rig.grab.Tick();
    rig.grab.RightButton(true, WindowPoint{50, 60});
    EXPECT_TRUE(rig.grabbed());
    ASSERT_TRUE(rig.mouse.last().anchor.has_value());
    EXPECT_EQ(*rig.mouse.last().anchor, (WindowPoint{50, 60}));
    rig.client.answers = true;
    rig.grab.Tick();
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
    rig.grab.RightButton(true, WindowPoint{5, 5});
    rig.client.lock.center = true;
    rig.grab.Tick();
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
    rig.grab.Tick();
    ASSERT_TRUE(rig.grabbed());
    rig.grab.FocusLost();
    rig.grab.RightButton(true, WindowPoint{30, 30});
    EXPECT_FALSE(rig.grabbed());
    rig.grab.Tick();
    EXPECT_FALSE(rig.grabbed());
}

TEST_F(MouseGrabTest, ButtonEventsUseTheirOwnStateWithoutAskingTheClient) {
    rig.grab.SetInGame(true);
    Focus();
    const int queries = rig.client.queries;
    rig.client.lock.current_position = true;
    rig.grab.RightButton(true, WindowPoint{40, 40});
    EXPECT_EQ(rig.client.queries, queries);
    EXPECT_FALSE(rig.grabbed()) << "the client has not seen the press yet";
    rig.grab.Tick();
    EXPECT_TRUE(rig.grabbed());
    rig.grab.RightButton(false, WindowPoint{40, 40});
    EXPECT_FALSE(rig.grabbed()) << "the release is in the event even though the client still pans";
    EXPECT_EQ(rig.client.queries, queries + 1);
}

TEST_F(MouseGrabTest, ALockInPlaceTheClientIsNotHoldingDoesNotGrab) {
    rig.grab.SetInGame(true);
    Focus();
    rig.client.lock.current_position = true;
    rig.grab.Tick();
    EXPECT_FALSE(rig.grabbed());
    rig.clock.frames += 60;
    rig.clock.ms += 1000;
    rig.grab.Tick();
    EXPECT_FALSE(rig.grabbed()) << "left over from a pan: the client is not warping the pointer back";
}

TEST_F(MouseGrabTest, ALockInPlaceTheClientKeepsHoldingGrabsAfterTenFramesAndAMoment) {
    rig.grab.SetInGame(true);
    Focus();
    rig.client.lock.current_position = true;
    const auto held = [&](std::uint64_t frames, std::uint64_t ms) {
        rig.clock.frames += frames;
        rig.clock.ms += ms;
        ++rig.client.lock.place_warps;
        rig.grab.Tick();
        return rig.grabbed();
    };
    EXPECT_FALSE(held(0, 0));
    EXPECT_FALSE(held(GrabPolicy::kPositionLockFrames, GrabPolicy::kPositionLockMs - 1));
    EXPECT_FALSE(held(0, 0)) << "frames alone are not enough";
    ASSERT_TRUE(held(0, 1));
    EXPECT_FALSE(rig.centered());
    ASSERT_TRUE(rig.mouse.last().anchor.has_value());
    EXPECT_EQ(*rig.mouse.last().anchor, (WindowPoint{300, 200}));
    rig.grab.Tick();
    EXPECT_TRUE(rig.grabbed()) << "held while the client stays locked";
    rig.client.lock.current_position = false;
    rig.grab.Tick();
    EXPECT_FALSE(rig.grabbed());
    ASSERT_TRUE(rig.mouse.last().restore.has_value());
    EXPECT_EQ(*rig.mouse.last().restore, (WindowPoint{300, 200}));
}

TEST_F(MouseGrabTest, WarpsDuringARightDragDoNotStartALockInPlace) {
    StartPan();
    for (int i = 0; i < 30; ++i) {
        ++rig.clock.frames;
        rig.clock.ms += 20;
        ++rig.client.lock.place_warps;
        rig.grab.Tick();
    }
    rig.grab.RightButton(false, WindowPoint{});
    ASSERT_FALSE(rig.grabbed());
    rig.clock.frames += 60;
    rig.clock.ms += 1000;
    rig.grab.Tick();
    EXPECT_FALSE(rig.grabbed());
}

TEST_F(MouseGrabTest, ReleaseMotionIsTakenOnceByTheFirstLaterMovingEvent) {
    StartPan();
    rig.clock.ms = 2000;
    rig.grab.RightButton(false, WindowPoint{});
    EXPECT_FALSE(rig.grab.TakeReleaseMotion(1999, true));
    EXPECT_FALSE(rig.grab.TakeReleaseMotion(2001, false));
    EXPECT_TRUE(rig.grab.TakeReleaseMotion(2001, true));
    EXPECT_FALSE(rig.grab.TakeReleaseMotion(2002, true));
    StartPan();
    EXPECT_FALSE(rig.grab.TakeReleaseMotion(3000, true));
}

TEST_F(MouseGrabTest, ACentreLockDuringARightDragSendsOnlyTheHandsMotion) {
    StartPan();
    rig.client.lock = MouseLock{true, false, 0};
    rig.mouse.landing = true;
    rig.grab.Tick();
    ASSERT_TRUE(rig.centered());
    // The drag was held at 120,80 and the centre is 400,300.
    EXPECT_EQ(rig.grab.LandingMotion({400, 300}, {0, 0}), (WindowPoint{0, 0}));
    EXPECT_EQ(rig.grab.LandingMotion({118, 87}, {-282, -213}), (WindowPoint{-2, 7}));
    rig.grab.Pin();
    EXPECT_EQ(rig.grab.LandingMotion({113, 90}, {-287, -210}), (WindowPoint{-5, 3}));
    EXPECT_EQ(rig.grab.LandingMotion({400, 300}, {287, 210}), (WindowPoint{0, 0})) << "the warp is not the hand";
    EXPECT_EQ(rig.grab.LandingMotion({404, 299}, {4, -1}), (WindowPoint{4, -1})) << "the warp has landed";
    EXPECT_EQ(rig.grab.LandingMotion({400, 300}, {0, 0}), (WindowPoint{0, 0}));
    EXPECT_EQ(rig.grab.LandingMotion({404, 299}, {4, -1}), (WindowPoint{4, -1})) << "the same way again is new motion";
}

TEST_F(MouseGrabTest, ACentreLockFromAFreeCursorSendsOnlyTheHandsMotion) {
    Focus();
    rig.client.lock.center = true;
    rig.mouse.landing = true;
    rig.grab.Tick();
    ASSERT_TRUE(rig.centered());
    // The pointer was at 300,200 when the lock began.
    EXPECT_EQ(rig.grab.LandingMotion({302, 200}, {-98, -100}), (WindowPoint{2, 0}));
    EXPECT_EQ(rig.grab.LandingMotion({400, 300}, {98, 100}), (WindowPoint{0, 0}));
}

TEST_F(MouseGrabTest, AWarpThatLandsAfterOrdinaryMotionIsNotSentEither) {
    StartPan();
    rig.client.lock = MouseLock{true, false, 0};
    rig.mouse.landing = true;
    rig.grab.Tick();
    EXPECT_EQ(rig.grab.LandingMotion({116, 80}, {-2, 0}), (WindowPoint{-2, 0}));
    EXPECT_EQ(rig.grab.LandingMotion({400, 300}, {284, 220}), (WindowPoint{0, 0}));
}

TEST_F(MouseGrabTest, EachCentreLockMeasuresFromItsOwnStart) {
    StartPan();
    rig.client.lock = MouseLock{true, false, 0};
    rig.mouse.landing = true;
    rig.grab.Tick();
    EXPECT_EQ(rig.grab.LandingMotion({140, 80}, {-260, -220}), (WindowPoint{20, 0}));
    rig.mouse.landing = false;
    rig.grab.Pin();
    EXPECT_EQ(rig.grab.LandingMotion({121, 80}, {-279, -220}), (WindowPoint{-279, -220})) << "no landing, no change";
    rig.mouse.landing = true;
    EXPECT_EQ(rig.grab.LandingMotion({121, 80}, {-279, -220}), (WindowPoint{1, 0}));
}

TEST_F(MouseGrabTest, CentringRaisesOneRecenter) {
    Focus();
    EXPECT_FALSE(rig.grab.TakeRecenter());
    rig.client.lock.center = true;
    rig.grab.Tick();
    EXPECT_TRUE(rig.grab.TakeRecenter());
    EXPECT_FALSE(rig.grab.TakeRecenter());
}

}
}
