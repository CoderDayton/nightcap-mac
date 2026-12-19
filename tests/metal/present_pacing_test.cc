// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <cstdint>

#include "metal/present_pacing.h"

namespace nightcap::metal {
namespace {

constexpr std::uint64_t kMs = 1'000'000;
constexpr std::uint64_t kSixtieth = 16'666'667;

TEST(PresentPacing, PresentTimeDoesNotLowerTheRate) {
    // The last frame was due at 100 ms but its present returned at 100.4 ms.
    EXPECT_EQ(MinimumDurationDue(0, kSixtieth, 100 * kMs, 100 * kMs + 400'000), 100 * kMs + kSixtieth);
}

TEST(PresentPacing, ALateFrameNeverBringsTheNextOneMoreThanTheSlackEarly) {
    EXPECT_EQ(MinimumDurationDue(0, kSixtieth, 100 * kMs, 110 * kMs), 110 * kMs + kSixtieth - kPresentSlackNs);
}

TEST(PresentPacing, TheFirstPacedFrameWaitsTheWholeInterval) {
    EXPECT_EQ(MinimumDurationDue(0, kSixtieth, 0, 100 * kMs), 100 * kMs + kSixtieth);
}

TEST(PresentPacing, ALaterAskedTimeWins) {
    EXPECT_EQ(MinimumDurationDue(200 * kMs, kSixtieth, 100 * kMs, 100 * kMs), 200 * kMs);
}

}  // namespace
}  // namespace nightcap::metal
