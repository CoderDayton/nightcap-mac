// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <string_view>

#include "nightcap/platform/application.h"

namespace nightcap::platform {
namespace {

std::string_view Drivers(const char* wayland_display, const char* chosen) {
    const char* drivers = PreferredVideoDrivers(wayland_display, chosen);
    return drivers != nullptr ? drivers : "";
}

TEST(VideoDriverTest, AWaylandSessionAsksForNativeWaylandFirst) {
    EXPECT_EQ(Drivers("wayland-0", nullptr), "wayland,x11");
    EXPECT_EQ(Drivers("wayland-0", ""), "wayland,x11");
}

TEST(VideoDriverTest, LeavesSdlsOrderWithoutWaylandOrWhenTheUserChose) {
    EXPECT_EQ(Drivers(nullptr, nullptr), "");
    EXPECT_EQ(Drivers("", nullptr), "");
    EXPECT_EQ(Drivers("wayland-0", "x11"), "");
}

}
}
