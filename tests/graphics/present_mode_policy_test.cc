// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/graphics/present_mode_policy.h"

#include <gtest/gtest.h>

#include <string_view>

#include "nightcap/config/settings.h"

namespace nightcap::graphics {
namespace {

using config::PresentMode;
using config::Vsync;

TEST(PresentModePolicyTest, ExplicitModesWinOverVsync) {
    for (const Vsync vsync : {Vsync::kOn, Vsync::kOff}) {
        EXPECT_EQ(ResolvePresentModePolicy(PresentMode::kFifo, vsync), PresentModePolicy::kFifo);
        EXPECT_EQ(ResolvePresentModePolicy(PresentMode::kMailbox, vsync), PresentModePolicy::kMailbox);
        EXPECT_EQ(ResolvePresentModePolicy(PresentMode::kImmediate, vsync), PresentModePolicy::kImmediate);
    }
}

TEST(PresentModePolicyTest, AutoFollowsVsync) {
    EXPECT_EQ(ResolvePresentModePolicy(PresentMode::kAuto, Vsync::kOn), PresentModePolicy::kVsync);
    EXPECT_EQ(ResolvePresentModePolicy(PresentMode::kAuto, Vsync::kOff), PresentModePolicy::kUnthrottled);
}

TEST(PresentModePolicyTest, DefaultsMatchTheConfigDefaults) {
    const config::GraphicsSettings defaults;
    EXPECT_EQ(CurrentPresentModePolicy(), ResolvePresentModePolicy(defaults.present_mode, defaults.vsync));
}

TEST(PresentModePolicyTest, SetPolicyIsWhatCallersRead) {
    const PresentModePolicy before = CurrentPresentModePolicy();
    SetPresentModePolicy(PresentModePolicy::kMailbox);
    EXPECT_EQ(CurrentPresentModePolicy(), PresentModePolicy::kMailbox);
    SetPresentModePolicy(before);
}

TEST(PresentModePolicyTest, SwapIntervalIsZeroOnlyWhenUnthrottled) {
    EXPECT_EQ(SwapIntervalFor(PresentModePolicy::kUnthrottled), 0);
    EXPECT_EQ(SwapIntervalFor(PresentModePolicy::kImmediate), 0);
    EXPECT_EQ(SwapIntervalFor(PresentModePolicy::kVsync), 1);
    EXPECT_EQ(SwapIntervalFor(PresentModePolicy::kFifo), 1);
    EXPECT_EQ(SwapIntervalFor(PresentModePolicy::kMailbox), 1);
    EXPECT_TRUE(IsUnthrottled(PresentModePolicy::kImmediate));
    EXPECT_FALSE(IsUnthrottled(PresentModePolicy::kMailbox));
}

TEST(PresentModePolicyTest, OnlySyncedPresentsCapTheGameAtTheRefreshRate) {
    EXPECT_EQ(ScreenFramesPerSecond(PresentModePolicy::kVsync, 120), 120);
    EXPECT_EQ(ScreenFramesPerSecond(PresentModePolicy::kFifo, 143.9), 144);
    for (const PresentModePolicy free :
         {PresentModePolicy::kUnthrottled, PresentModePolicy::kImmediate, PresentModePolicy::kMailbox}) {
        EXPECT_EQ(ScreenFramesPerSecond(free, 120), kUnsyncedScreenFramesPerSecond);
    }
    EXPECT_EQ(ScreenFramesPerSecond(PresentModePolicy::kVsync, 0), 60);
}

TEST(PresentModePolicyTest, Names) {
    EXPECT_EQ(std::string_view(PresentModePolicyName(PresentModePolicy::kVsync)), "vsync");
    EXPECT_EQ(std::string_view(PresentModePolicyName(PresentModePolicy::kUnthrottled)), "unthrottled");
    EXPECT_EQ(std::string_view(PresentModePolicyName(PresentModePolicy::kFifo)), "fifo");
    EXPECT_EQ(std::string_view(PresentModePolicyName(PresentModePolicy::kMailbox)), "mailbox");
    EXPECT_EQ(std::string_view(PresentModePolicyName(PresentModePolicy::kImmediate)), "immediate");
}

}
}
