// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/platform/display_refresh.h"

#include <gtest/gtest.h>

#include <limits>

namespace nightcap::platform {
namespace {

TEST(DisplayRefreshTest, AnUnusableCurrentRateIsInvalid) {
    EXPECT_FALSE(NormalizeDisplayRefreshCapabilities(0.0F, {60.0F}).valid());
    EXPECT_FALSE(NormalizeDisplayRefreshCapabilities(std::numeric_limits<float>::quiet_NaN(), {60.0F}).valid());
    EXPECT_FALSE(QuerySdlDisplayRefreshCapabilities(std::uint32_t{0}).valid());
    EXPECT_FALSE(QuerySdlDisplayRefreshCapabilities(static_cast<SDL_Window*>(nullptr)).valid());
}

TEST(DisplayRefreshTest, SortsAddsTheCurrentRateAndDropsNearDuplicates) {
    const DisplayRefreshCapabilities caps = NormalizeDisplayRefreshCapabilities(
        144.0F, {60.0F, 59.94F, 60.005F, -1.0F, 120.0F, std::numeric_limits<float>::infinity()});
    EXPECT_FLOAT_EQ(caps.current_hz, 144.0F);
    ASSERT_EQ(caps.supported_hz.size(), 4U);
    EXPECT_FLOAT_EQ(caps.supported_hz[0], 59.94F);
    EXPECT_FLOAT_EQ(caps.supported_hz[1], 60.0F);
    EXPECT_FLOAT_EQ(caps.supported_hz[2], 120.0F);
    EXPECT_FLOAT_EQ(caps.supported_hz[3], 144.0F);
}

}
}
