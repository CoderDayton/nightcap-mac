// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/desktop/appearance.h"

#include <gtest/gtest.h>

namespace nightcap::desktop {
namespace {

TEST(DesktopAppearance, PortalValuesMapToSchemes) {
    EXPECT_EQ(ColorSchemeFromPortal(0), ColorScheme::kNoPreference);
    EXPECT_EQ(ColorSchemeFromPortal(1), ColorScheme::kDark);
    EXPECT_EQ(ColorSchemeFromPortal(2), ColorScheme::kLight);
    EXPECT_EQ(ColorSchemeFromPortal(3), std::nullopt);
}

TEST(DesktopAppearance, KdesDoubleClickTimeIsText) {
    EXPECT_EQ(DoubleClickTimeFromText("650"), 650);
    for (const char* unusable : {"", "0", "-5", "fast", "650ms"}) {
        EXPECT_EQ(DoubleClickTimeFromText(unusable), std::nullopt) << unusable;
    }
}

}
}
