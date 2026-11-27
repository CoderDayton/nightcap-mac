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

TEST(CaptureClock, SpacesABurstBySampleCount) {
  CaptureClock clock;
  EXPECT_EQ(clock.stamp(1000 * kMs, kSlice, kRate), 990 * kMs);
  // Three slices handed over together 30 ms later.
  EXPECT_EQ(clock.stamp(1030 * kMs, kSlice, kRate), 1000 * kMs);
  EXPECT_EQ(clock.stamp(1030 * kMs, kSlice, kRate), 1010 * kMs);
  EXPECT_EQ(clock.stamp(1030 * kMs, kSlice, kRate), 1020 * kMs);
}

TEST(CaptureClock, ReanchorsWhenTheCountDriftsFromTheClock) {
  CaptureClock clock;
  (void)clock.stamp(1000 * kMs, kSlice, kRate);
  // A gap in delivery (a stalled device) longer than the slack.
  EXPECT_EQ(clock.stamp(2000 * kMs, kSlice, kRate), 1990 * kMs);
  EXPECT_EQ(clock.stamp(2010 * kMs, kSlice, kRate), 2000 * kMs);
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
