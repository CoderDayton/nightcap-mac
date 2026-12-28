// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/perf/saved_graphics.h"

#include <gtest/gtest.h>

namespace nightcap::perf {
namespace {

constexpr std::string_view kSettings =
    "<roblox version=\"4\">\n\t<Item class=\"UserGameSettings\" referent=\"RBX0\">\n\t\t<Properties>\n"
    "\t\t\t<int name=\"FramerateCap\">120</int>\n"
    "\t\t\t<token name=\"GraphicsOptimizationMode\">1</token>\n"
    "\t\t\t<int name=\"GraphicsQualityLevel\">17</int>\n"
    "\t\t\t<bool name=\"MaxQualityEnabled\">false</bool>\n"
    "\t\t\t<token name=\"SavedQualityLevel\">8</token>\n"
    "\t\t</Properties>\n\t</Item>\n</roblox>\n";

TEST(SavedGraphicsTest, ReadsTheClientsSavedQuality) {
    const SavedGraphics saved = ParseSavedGraphics(kSettings);
    EXPECT_EQ(saved.saved_quality, 8);
    EXPECT_EQ(saved.graphics_quality, 17);
    EXPECT_EQ(saved.optimization_mode, 1);
    EXPECT_EQ(saved.max_quality, false);
    EXPECT_EQ(saved.frame_rate_cap, 120);
    EXPECT_EQ(ParseSavedGraphics("<int name=\"FramerateCap\">-1</int>").frame_rate_cap, -1);
    EXPECT_EQ(DescribeSavedGraphics(saved, std::nullopt),
              "[quality] saved mode=manual level=8 graphics_quality_level=17 optimization_mode=1 max_quality=off");
}

TEST(SavedGraphicsTest, AutomaticMissingValuesAndTheOverrideFlag) {
    const SavedGraphics automatic = ParseSavedGraphics("<token name=\"SavedQualityLevel\">0</token>");
    EXPECT_EQ(
        DescribeSavedGraphics(automatic, 3),
        "[quality] saved mode=automatic graphics_quality_level=unknown optimization_mode=unknown max_quality=unknown "
        "fflag_override=3");
    EXPECT_EQ(
        DescribeSavedGraphics(ParseSavedGraphics(""), std::nullopt),
        "[quality] saved mode=unknown graphics_quality_level=unknown optimization_mode=unknown max_quality=unknown");
    EXPECT_FALSE(ParseSavedGraphics("<int name=\"GraphicsQualityLevel\">x</int>").graphics_quality);
}

TEST(SavedGraphicsTest, FindsANumberFlagAsANumberOrAString) {
    EXPECT_EQ(FlagNumber(R"({"DFIntDebugFRMQualityLevelOverride": "4", "X": 1})", kQualityOverrideFlag), 4);
    EXPECT_EQ(FlagNumber(R"({"DFIntDebugFRMQualityLevelOverride":12})", kQualityOverrideFlag), 12);
    EXPECT_FALSE(FlagNumber(R"({"Other": 1})", kQualityOverrideFlag));
    EXPECT_FALSE(FlagNumber(R"({"DFIntDebugFRMQualityLevelOverride": "x"})", kQualityOverrideFlag));
}

}
}
