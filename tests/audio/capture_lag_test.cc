// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/audio/capture_lag.h"

#include <gtest/gtest.h>

#include <cstdint>

namespace nightcap::audio {
namespace {

constexpr std::uint64_t kMs = 1'000'000;
constexpr double kRate = 48000;
constexpr std::uint64_t kSlice = 480;  // 10 ms

TEST(CaptureLag, KeepsUpWithASteadyMic) {
    CaptureLag lag;
    const std::uint64_t late[] = {0, 3, 1, 0, 2, 3, 0, 1};
    for (std::uint64_t slice = 0; slice < 60'000; ++slice) {  // ten minutes
        ASSERT_FALSE(lag.behind((1000 + 10 * slice + late[slice % 8]) * kMs, kSlice, kRate)) << "slice " << slice;
    }
}

// SDL's PulseAudio reader reads one fragment per wake-up signal, so a signal
// lost while it was busy leaves a fragment queued for good: the mic then
// delivers a slice less than the clock says, and stays that far behind.
TEST(CaptureLag, NoticesAMicThatKeepsFallingBehind) {
    CaptureLag lag;
    std::uint64_t now = 1000 * kMs;
    std::uint64_t lost = 0;
    std::uint64_t first_behind = 0;
    for (std::uint64_t slice = 0; slice < 6'000 && first_behind == 0; ++slice) {
        now += 10 * kMs;
        if (slice % 100 == 99) {
            ++lost;  // once a second, this wake-up's slice stays queued
            continue;
        }
        if (lag.behind(now, kSlice, kRate)) first_behind = now;
        if (first_behind == 0) {
            ASSERT_LE(lost * 10, 150u + 30u) << "lagging this far should have been noticed";
        }
    }
    ASSERT_NE(first_behind, 0u);
    // 150 ms behind after 15 lost slices, then held for a second.
    EXPECT_GE(lost, 15u);
    EXPECT_LE(lost, 18u);
}

TEST(CaptureLag, RidesOutAStall) {
    CaptureLag lag;
    std::uint64_t now = 1000 * kMs;
    for (int slice = 0; slice < 100; ++slice) ASSERT_FALSE(lag.behind(now += 10 * kMs, kSlice, kRate));
    // Nothing for 400 ms, then the backlog handed over slice by slice at once.
    now += 400 * kMs;
    for (int slice = 0; slice < 40; ++slice) ASSERT_FALSE(lag.behind(now, kSlice, kRate));
    for (int slice = 0; slice < 500; ++slice) ASSERT_FALSE(lag.behind(now += 10 * kMs, kSlice, kRate));
}

TEST(CaptureLag, ToleratesASlowDeviceClock) {
    CaptureLag lag;
    // 100 ppm slow, a cheap sound card, for ten minutes.
    std::uint64_t now = 1000 * kMs;
    for (int slice = 0; slice < 60'000; ++slice) {
        now += 10 * kMs + 1'000;
        ASSERT_FALSE(lag.behind(now, kSlice, kRate)) << "slice " << slice;
    }
}

// A slow device clock gains lag smoothly with nothing queued, and a reopen
// wouldn't help it.
TEST(CaptureLag, IgnoresLagThatBuildsSlowerThanAMillisecondASecond) {
    CaptureLag lag;
    std::uint64_t now = 1000 * kMs;
    for (int slice = 0; slice < 180'000; ++slice) {  // 500 ppm slow for 30 minutes
        now += 10 * kMs + 5'000;
        ASSERT_FALSE(lag.behind(now, kSlice, kRate)) << "slice " << slice;
    }
}

TEST(CaptureLag, ResetStartsOver) {
    CaptureLag lag;
    std::uint64_t now = 1000 * kMs;
    (void)lag.behind(now, kSlice, kRate);
    // 300 ms short at once, and still short a second later.
    now += 310 * kMs;
    EXPECT_FALSE(lag.behind(now, kSlice, kRate));
    for (int slice = 0; slice < 100; ++slice) (void)lag.behind(now += 10 * kMs, kSlice, kRate);
    EXPECT_TRUE(lag.behind(now += 10 * kMs, kSlice, kRate));
    lag.reset();
    for (int slice = 0; slice < 300; ++slice) ASSERT_FALSE(lag.behind(now += 10 * kMs, kSlice, kRate));
}

}
}
