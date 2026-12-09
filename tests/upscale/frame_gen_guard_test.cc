// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/upscale/frame_gen_guard.h"

#include <gtest/gtest.h>

namespace nightcap::upscale {
namespace {

using Change = FrameGenGuard::Change;

// 1-based; 0 when it never changed.
int ChangedAfter(FrameGenGuard& guard, FrameGenGuard::Sample sample, int frames) {
    for (int frame = 1; frame <= frames; ++frame) {
        if (guard.Step(sample) != Change::kNone) return frame;
    }
    return 0;
}

FrameGenGuard Paused() {
    FrameGenGuard guard;
    // Generation costing more than the game's own GPU work.
    EXPECT_NE(ChangedAfter(guard, {10.0, 10.0, 6.0}, 60), 0);
    EXPECT_TRUE(guard.paused());
    return guard;
}

TEST(FrameGenGuard, KeepsGeneratingWhenItLeavesMoreFramesOnScreen) {
    // 240 real frames a second with the GPU nearly full: 480 shown beats the
    // 300 there would be without it.
    FrameGenGuard guard;
    EXPECT_EQ(ChangedAfter(guard, {4.17, 4.1, 0.9}, 1000), 0);
    EXPECT_FALSE(guard.paused());
}

TEST(FrameGenGuard, KeepsGeneratingWhileTheCpuSetsTheFrameRate) {
    FrameGenGuard guard;
    EXPECT_EQ(ChangedAfter(guard, {4.0, 1.5, 0.9}, 1000), 0);
}

TEST(FrameGenGuard, PausesWhenGeneratingLeavesFewerFramesOnScreen) {
    // 10 ms a real frame, 4 of it the game's: 200 shown against 250 without.
    FrameGenGuard guard;
    EXPECT_EQ(ChangedAfter(guard, {10.0, 10.0, 6.0}, 60), 60);
    EXPECT_TRUE(guard.paused());
}

TEST(FrameGenGuard, PausesBelowSixtyRealFrames) {
    // The CPU sets 50 real frames; the GPU has room, but the delay and the
    // gaps between real frames grow too large.
    FrameGenGuard guard;
    EXPECT_EQ(ChangedAfter(guard, {20.0, 5.0, 1.0}, 60), 60);
    EXPECT_TRUE(guard.paused());
}

TEST(FrameGenGuard, ABriefSlowdownDoesNotPause) {
    FrameGenGuard guard;
    EXPECT_EQ(ChangedAfter(guard, {20.0, 5.0, 1.0}, 59), 0);
    EXPECT_EQ(ChangedAfter(guard, {4.0, 1.5, 0.9}, 1), 0);
    EXPECT_EQ(ChangedAfter(guard, {20.0, 5.0, 1.0}, 59), 0);
    EXPECT_FALSE(guard.paused());
}

TEST(FrameGenGuard, WhilePausedJudgesByWhatGeneratingLastCost) {
    // Paused, nothing generates, so the samples carry no cost. With the 6 ms
    // it last took, 4 ms frames would become 9 ms ones: fewer shown.
    FrameGenGuard guard = Paused();
    EXPECT_EQ(ChangedAfter(guard, {4.0, 3.0, 0.0}, 600), 0);
    EXPECT_TRUE(guard.paused());
}

TEST(FrameGenGuard, StaysPausedJustAboveSixty) {
    // 62 real frames and an idle GPU: generating would hold them there,
    // too close to the floor to switch back and forth.
    FrameGenGuard guard;
    EXPECT_NE(ChangedAfter(guard, {20.0, 5.0, 1.0}, 60), 0);
    EXPECT_EQ(ChangedAfter(guard, {16.0, 4.0, 0.0}, 600), 0);
    EXPECT_TRUE(guard.paused());
}

TEST(FrameGenGuard, OncePausedKnowsTheCpuLimit) {
    // From a game: 294 real frames, 1.68 ms of them the game's GPU work. Its
    // first pause takes 595 frames for what it would do alone; paused, the
    // CPU sets 291, so 588 shown is the better.
    FrameGenGuard guard;
    EXPECT_EQ(ChangedAfter(guard, {3.40, 3.18, 1.50}, 60), 60);
    EXPECT_EQ(ChangedAfter(guard, {3.43, 1.51, 0.0}, 120), 120);
    EXPECT_FALSE(guard.paused());
    EXPECT_EQ(ChangedAfter(guard, {3.40, 3.18, 1.50}, 1000), 0);
}

TEST(FrameGenGuard, ResumesAfterTwoSecondsOfRoom) {
    FrameGenGuard guard;
    EXPECT_NE(ChangedAfter(guard, {20.0, 5.0, 1.0}, 60), 0);
    EXPECT_EQ(ChangedAfter(guard, {8.0, 4.0, 0.0}, 120), 120);
    EXPECT_FALSE(guard.paused());
}

TEST(FrameGenGuard, HalvesTheMotionBeforePausing) {
    FrameGenGuard guard;
    FrameGenGuard::Sample losing{10.0, 10.0, 6.0};
    losing.may_halve = true;
    for (int frame = 1; frame < 60; ++frame) ASSERT_EQ(guard.Step(losing), Change::kNone);
    EXPECT_EQ(guard.Step(losing), Change::kHalved);
    EXPECT_TRUE(guard.halved());
    EXPECT_FALSE(guard.paused());
}

TEST(FrameGenGuard, PausesWhenHalfTheMotionStillLeavesFewerFrames) {
    FrameGenGuard guard;
    FrameGenGuard::Sample losing{10.0, 10.0, 6.0};
    losing.may_halve = true;
    EXPECT_EQ(ChangedAfter(guard, losing, 60), 60);
    EXPECT_EQ(ChangedAfter(guard, losing, 60), 60);
    EXPECT_TRUE(guard.paused());
    EXPECT_TRUE(guard.halved());
}

TEST(FrameGenGuard, KeepsGeneratingAtHalfOnceThatLeavesMoreFrames) {
    FrameGenGuard guard;
    FrameGenGuard::Sample losing{10.0, 10.0, 6.0};
    losing.may_halve = true;
    EXPECT_EQ(ChangedAfter(guard, losing, 60), 60);
    // Half the motion work: 7 ms a real frame, 4 of it the game's.
    FrameGenGuard::Sample halved{7.0, 6.9, 2.9};
    halved.may_halve = true;
    EXPECT_EQ(ChangedAfter(guard, halved, 1000), 0);
    EXPECT_FALSE(guard.paused());
}

}
}
