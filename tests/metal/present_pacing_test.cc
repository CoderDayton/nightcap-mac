// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>

#include "metal/present_pacing.h"

namespace nightcap::metal {
namespace {

constexpr std::uint64_t kMs = 1'000'000;
constexpr std::uint64_t kSixtieth = 16'666'667;

TEST(PresentPacing, PresentTimeDoesNotLowerTheRate) {
    PresentPacer pacer;
    const std::uint64_t slot = pacer.Due(0, kSixtieth, 100 * kMs, 100 * kMs);
    // Its present returned 0.4 ms after it was due.
    EXPECT_EQ(pacer.Due(0, kSixtieth, slot, slot + 400'000), slot + kSixtieth);
}

TEST(PresentPacing, ALateFrameNeverBringsTheNextOneMoreThanTheSlackEarly) {
    PresentPacer pacer;
    const std::uint64_t slot = pacer.Due(0, kSixtieth, 100 * kMs, 100 * kMs);
    const std::uint64_t shown = slot + 10 * kMs;
    EXPECT_EQ(pacer.Due(0, kSixtieth, shown, shown), shown + kSixtieth - kPresentSlackNs);
}

TEST(PresentPacing, TheFirstPacedFrameWaitsTheWholeInterval) {
    PresentPacer pacer;
    EXPECT_EQ(pacer.Due(0, kSixtieth, 100 * kMs, 100 * kMs), 100 * kMs + kSixtieth);
    pacer.Reset();
    EXPECT_EQ(pacer.Due(0, kSixtieth, 200 * kMs, 200 * kMs), 200 * kMs + kSixtieth);
}

TEST(PresentPacing, ALaterAskedTimeWins) {
    PresentPacer pacer;
    EXPECT_EQ(pacer.Due(200 * kMs, kSixtieth, 100 * kMs, 100 * kMs), 200 * kMs);
}

// A game with its own steady clock, one frame a tick, that shows each frame through the pacer.
struct Game {
    PresentPacer pacer;
    std::uint64_t clock = 1000 * kMs, shown = clock;
    std::uint64_t waited = 0;
    std::uint64_t present_time = 0;

    void Frame(std::uint64_t late = 0) {
        clock += kSixtieth;
        const std::uint64_t ready = std::max(clock + late, shown);
        const std::uint64_t before = shown;
        const std::uint64_t started = std::max(ready, pacer.Due(0, kSixtieth, ready, shown));
        waited = started - ready;
        shown = started + present_time;
        shortest = std::min(shortest, shown - before);
    }
    std::uint64_t shortest = kSixtieth;
};

TEST(PresentPacing, FramesStopWaitingInLineAfterALateFrame) {
    Game game;
    for (int i = 0; i < 60; ++i) game.Frame();
    game.Frame(15 * kMs);
    for (int i = 0; i < 3; ++i) game.Frame();
    EXPECT_GT(game.waited, 10 * kMs);
    for (int i = 0; i < 120; ++i) game.Frame();
    EXPECT_LE(game.waited, kSixtieth / 4 + kPresentSlackNs);
    EXPECT_GE(game.shortest, kSixtieth - kPresentSlackNs);
}

TEST(PresentPacing, FramesStopWaitingInLineWhenPresentTimeLimitsTheCatchUp) {
    Game game;
    game.present_time = 950'000;
    for (int i = 0; i < 60; ++i) game.Frame();
    game.Frame(15 * kMs);
    for (int i = 0; i < 600; ++i) game.Frame();
    EXPECT_LE(game.waited, kSixtieth / 4 + kPresentSlackNs);
}

TEST(PresentPacing, AGameThatOnlyWaitsForThePresentKeepsTheAskedRate) {
    PresentPacer pacer;
    std::uint64_t shown = 1000 * kMs;
    const std::uint64_t start = shown;
    constexpr int kFrames = 1000;
    for (int i = 0; i < kFrames; ++i) shown = pacer.Due(0, kSixtieth, start, shown);
    EXPECT_GE(shown - start, kFrames * kSixtieth);
}

TEST(PresentPacing, TheFirstFrameEverShownIsNotALateOne) {
    PresentPacer pacer;
    const std::uint64_t start = 1000 * kMs;
    std::uint64_t shown = 0;
    constexpr int kFrames = 1000;
    for (int i = 0; i <= kFrames; ++i) shown = std::max(start, pacer.Due(0, kSixtieth, start, shown));
    EXPECT_GE(shown - start, kFrames * kSixtieth);
}

}  // namespace
}  // namespace nightcap::metal
