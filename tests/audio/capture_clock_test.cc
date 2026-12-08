// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/audio/capture_clock.h"

#include <gtest/gtest.h>

#include <cstdint>

namespace nightcap::audio {
namespace {

constexpr std::uint64_t kMs = 1'000'000;
constexpr double kRate = 48000;
constexpr std::uint64_t kSlice = 480;
// Steering moves a stamp by at most 1% of a 10 ms slice per slice.
constexpr double kSteer = 0.1 * kMs;

TEST(CaptureClock, SpacesABurstBySampleCount) {
    CaptureClock clock;
    EXPECT_EQ(clock.stamp(1000 * kMs, kSlice, kRate), 990 * kMs);
    // Three slices handed over together 30 ms later.
    const std::uint64_t first = clock.stamp(1030 * kMs, kSlice, kRate);
    const std::uint64_t second = clock.stamp(1030 * kMs, kSlice, kRate);
    const std::uint64_t third = clock.stamp(1030 * kMs, kSlice, kRate);
    EXPECT_NEAR(static_cast<double>(first), 1000.0 * kMs, kSteer);
    EXPECT_NEAR(static_cast<double>(second - first), 10.0 * kMs, kSteer);
    EXPECT_NEAR(static_cast<double>(third - second), 10.0 * kMs, kSteer);
}

TEST(CaptureClock, FollowsADriftingDeviceWithoutJumps) {
    CaptureClock clock;
    // The device runs 0.1% slow: each 10 ms slice arrives 10.01 ms after the last.
    std::uint64_t now = 1000 * kMs;
    std::uint64_t last = clock.stamp(now, kSlice, kRate);
    double worst_step = 0;
    double error = 0;
    for (int slice = 1; slice < 60'000; ++slice) {  // ten minutes
        now += 10 * kMs + 10'000;
        const std::uint64_t stamp = clock.stamp(now, kSlice, kRate);
        const double step = static_cast<double>(stamp - last) - 10.0 * kMs;
        worst_step = std::max(worst_step, step < 0 ? -step : step);
        error = static_cast<double>(now - 10 * kMs) - static_cast<double>(stamp);
        last = stamp;
    }
    EXPECT_LE(worst_step, kSteer + 1);
    EXPECT_LT(error < 0 ? -error : error, 2.0 * kMs) << "the count stopped following the clock";
}

TEST(CaptureClock, FollowsAFastDeviceWithoutJumps) {
    CaptureClock clock;
    std::uint64_t now = 1000 * kMs;
    std::uint64_t last = clock.stamp(now, kSlice, kRate);
    for (int slice = 1; slice < 60'000; ++slice) {
        now += 10 * kMs - 10'000;
        const std::uint64_t stamp = clock.stamp(now, kSlice, kRate);
        ASSERT_LE(stamp, now - 10 * kMs);
        ASSERT_NEAR(static_cast<double>(stamp - last), 10.0 * kMs, kSteer);
        last = stamp;
    }
}

TEST(CaptureClock, NeverStampsAfterTheClock) {
    CaptureClock clock;
    // Several slices queued before the first wake-up, then wake-ups up to 3 ms late.
    std::uint64_t last = 0;
    for (int slice = 0; slice < 4; ++slice) {
        const std::uint64_t stamp = clock.stamp(1000 * kMs, kSlice, kRate);
        EXPECT_LE(stamp, 990 * kMs);
        EXPECT_GE(stamp, last);
        last = stamp;
    }
    const std::uint64_t late[] = {0, 3, 1, 0, 2, 3, 0, 1};
    for (std::uint64_t slice = 1; slice <= 400; ++slice) {
        const std::uint64_t now = (1000 + 10 * slice + late[slice % 8]) * kMs;
        const std::uint64_t stamp = clock.stamp(now, kSlice, kRate);
        ASSERT_LE(stamp, now - 10 * kMs);
        ASSERT_GE(stamp, last);
        last = stamp;
    }
}

TEST(CaptureClock, ResyncsAfterAStall) {
    CaptureClock clock;
    (void)clock.stamp(1000 * kMs, kSlice, kRate);
    EXPECT_EQ(clock.stamp(2000 * kMs, kSlice, kRate), 1990 * kMs);
    EXPECT_NEAR(static_cast<double>(clock.stamp(2010 * kMs, kSlice, kRate)), 2000.0 * kMs, kSteer);
}

TEST(CaptureClock, ResetStartsFromTheClock) {
    CaptureClock clock;
    (void)clock.stamp(1000 * kMs, kSlice, kRate);
    clock.reset();
    EXPECT_EQ(clock.stamp(1015 * kMs, kSlice, kRate), 1005 * kMs);
}

TEST(CaptureClock, NeverGoesBelowZero) {
    CaptureClock clock;
    EXPECT_EQ(clock.stamp(3 * kMs, kSlice, kRate), 0u);
}

}
}
