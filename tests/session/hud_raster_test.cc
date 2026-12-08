// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "session/hud_raster.h"

#include <gtest/gtest.h>

#include <cstdlib>

namespace nightcap::session::hud {
namespace {

std::optional<std::filesystem::path> GoldenFont() {
    const std::optional<std::filesystem::path> font = MatchFont("DejaVu Sans:bold");
    if (!font || font->filename() != "DejaVuSans-Bold.ttf") return std::nullopt;
    return font;
}

std::array<std::uint8_t, 4> Pixel(const Image& image, std::uint32_t x, std::uint32_t y) {
    const std::size_t at = (std::size_t{y} * image.width + x) * 4;
    return {image.rgba[at], image.rgba[at + 1], image.rgba[at + 2], image.rgba[at + 3]};
}

std::size_t CountNear(const Image& image, Color color) {
    std::size_t count = 0;
    for (std::size_t at = 0; at < image.rgba.size(); at += 4) {
        if (std::abs(image.rgba[at] - color.r) < 12 && std::abs(image.rgba[at + 1] - color.g) < 12 &&
            std::abs(image.rgba[at + 2] - color.b) < 12 && image.rgba[at + 3] > 200) {
            ++count;
        }
    }
    return count;
}

std::uint64_t AlphaSum(const Image& image) {
    std::uint64_t sum = 0;
    for (std::size_t at = 3; at < image.rgba.size(); at += 4) sum += image.rgba[at];
    return sum;
}

const std::array<std::uint8_t, 4> kPanelPixel = {0x12, 0x12, 0x15, 191};
constexpr std::uint32_t kPopupOne = 164;
constexpr std::uint32_t kPopupTwo = 323;
constexpr std::uint32_t kHudOne = 190;
constexpr std::uint32_t kHudTwo = 383;
constexpr double kAlphaOne = 1333234;

class HudRasterTest : public ::testing::Test {
protected:
    void SetUp() override {
        font_ = GoldenFont();
        if (!font_) GTEST_SKIP() << "DejaVu Sans Bold is not installed";
    }

    std::optional<std::filesystem::path> font_;
};

TEST_F(HudRasterTest, DrawsTheLocationPopupAtScaleOneAndTwo) {
    Raster raster({}, font_);
    const std::optional<Image> one = raster.Popup("Ashburn, US", 1.0F, 1000.0F);
    ASSERT_TRUE(one);
    EXPECT_EQ(one->height, 44U);
    EXPECT_EQ(one->width, kPopupOne);
    EXPECT_EQ(Pixel(*one, 0, 0)[3], 0);
    EXPECT_EQ(Pixel(*one, one->width - 9, 22), kPanelPixel);
    EXPECT_EQ(Pixel(*one, 24, 20), kPanelPixel);
    EXPECT_EQ(Pixel(*one, 24, 15)[0], 255);
    EXPECT_GT(Pixel(*one, 24, 15)[3], 240);
    EXPECT_NEAR(static_cast<double>(AlphaSum(*one)), kAlphaOne, kAlphaOne * 0.02);

    const std::optional<Image> two = raster.Popup("Ashburn, US", 2.0F, 2000.0F);
    ASSERT_TRUE(two);
    EXPECT_EQ(two->height, 88U);
    EXPECT_EQ(two->width, kPopupTwo);
    EXPECT_EQ(Pixel(*two, 48, 40), kPanelPixel);
    EXPECT_NEAR(static_cast<double>(AlphaSum(*two)), 4.0 * kAlphaOne, kAlphaOne * 0.1);
}

TEST_F(HudRasterTest, CapsThePopupTextToTheRoomGiven) {
    Raster raster({}, font_);
    const std::optional<Image> wide = raster.Popup("A very long place name, somewhere", 1.0F, 1000.0F);
    const std::optional<Image> narrow = raster.Popup("A very long place name, somewhere", 1.0F, 60.0F);
    ASSERT_TRUE(wide && narrow);
    EXPECT_EQ(narrow->width, PopupWidth(60.0F, 1.0F));
    EXPECT_LT(narrow->width, wide->width);
}

TEST_F(HudRasterTest, DrawsTheHudAtScaleOneAndTwo) {
    Raster raster({}, font_);
    const std::optional<Image> one = raster.Hud({true, 60, true, 45, PingRating::kGood}, 1.0F);
    ASSERT_TRUE(one);
    EXPECT_EQ(one->height, 44U);
    EXPECT_EQ(one->width, kHudOne);
    EXPECT_EQ(Pixel(*one, 0, 0)[3], 0);
    EXPECT_EQ(Pixel(*one, 8, 22), kPanelPixel);
    EXPECT_GT(CountNear(*one, kGood), 20U);
    const std::optional<Image> two = raster.Hud({true, 60, true, 45, PingRating::kGood}, 2.0F);
    ASSERT_TRUE(two);
    EXPECT_EQ(two->height, 88U);
    EXPECT_EQ(two->width, kHudTwo);
    EXPECT_GT(CountNear(*two, kGood), 4 * CountNear(*one, kGood) - 20);
}

TEST_F(HudRasterTest, KeepsTheHudWidthWhileTheNumbersChange) {
    Raster raster({}, font_);
    const auto a = raster.Hud({true, 7, true, 12, PingRating::kGood}, 1.0F);
    const auto b = raster.Hud({true, 144, true, 999, PingRating::kPoor}, 1.0F);
    const auto unknown = raster.Hud({true, -1, true, -1, PingRating::kGood}, 1.0F);
    ASSERT_TRUE(a && b && unknown);
    EXPECT_EQ(a->width, b->width);
    EXPECT_EQ(a->width, unknown->width);
    EXPECT_GT(CountNear(*b, kPoor), 0U);
    EXPECT_EQ(CountNear(*b, kGood), 0U);
    EXPECT_EQ(CountNear(*unknown, kGood), 0U);
    EXPECT_EQ(CountNear(*unknown, kPoor), 0U);
}

TEST_F(HudRasterTest, DrawsOnlyTheReadingsAskedFor) {
    Raster raster({}, font_);
    const auto fps = raster.Hud({true, 60, false, -1, PingRating::kGood}, 1.0F);
    const auto both = raster.Hud({true, 60, true, 45, PingRating::kGood}, 1.0F);
    ASSERT_TRUE(fps && both);
    EXPECT_LT(fps->width, both->width);
    EXPECT_EQ(CountNear(*fps, kGood), 0U);
    EXPECT_FALSE(raster.Hud({false, -1, false, -1, PingRating::kGood}, 1.0F));
}

TEST(HudRasterFailure, AMissingFontFailsOnceWithoutRetrying) {
    Raster raster({}, std::filesystem::path("/nonexistent/font.ttf"));
    EXPECT_FALSE(raster.Ready(1.0F));
    EXPECT_FALSE(raster.Popup("Ashburn", 1.0F, 100.0F));
    EXPECT_FALSE(raster.Ready(1.0F));
}

}
}
