// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <SDL3/SDL.h>
#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <string>

#include "nightcap/platform/cursor.h"
#include "window/stock_cursors.h"

namespace nightcap::window {
namespace {

// Opaque white, half-clear black, and two clear pixels.
CursorImage Picture() {
    CursorImage image;
    image.width = 2;
    image.height = 2;
    image.rgba = {255, 255, 255, 255, 0, 0, 0, 128, 0, 0, 0, 0, 0, 0, 0, 0};
    return image;
}

class StockCursorsTest : public ::testing::Test {
protected:
    void SetUp() override {
        std::string pattern = (std::filesystem::temp_directory_path() / "stock-cursors-XXXXXX").string();
        ASSERT_NE(::mkdtemp(pattern.data()), nullptr);
        folder_ = pattern;
    }
    void TearDown() override { std::filesystem::remove_all(folder_); }

    std::string Save(const CursorImage& image, const char* name) {
        const std::string file = (folder_ / name).string();
        SDL_Surface* surface =
            SDL_CreateSurfaceFrom(static_cast<int>(image.width), static_cast<int>(image.height), SDL_PIXELFORMAT_RGBA32,
                                  const_cast<std::uint8_t*>(image.rgba.data()), static_cast<int>(image.width * 4));
        EXPECT_NE(surface, nullptr) << SDL_GetError();
        EXPECT_TRUE(SDL_SavePNG(surface, file.c_str())) << SDL_GetError();
        SDL_DestroySurface(surface);
        return file;
    }

    std::filesystem::path folder_;
    StockCursors stock_;
};

TEST_F(StockCursorsTest, KnowsThePictureAFileHolds) {
    ASSERT_TRUE(stock_.Add(Save(Picture(), "ibeam.png").c_str(), CursorShape::kText));
    EXPECT_EQ(stock_.Match(Picture()), CursorShape::kText);

    CursorImage cleared = Picture();
    cleared.rgba[8] = 200;
    EXPECT_EQ(stock_.Match(cleared), CursorShape::kText) << "a clear pixel has no colour to compare";
}

TEST_F(StockCursorsTest, OnePictureForTwoCursorsIsTheFirst) {
    const std::string file = Save(Picture(), "picked.png");
    ASSERT_TRUE(stock_.Add(file.c_str(), CursorShape::kArrow));
    ASSERT_TRUE(stock_.Add(file.c_str(), CursorShape::kPointer));
    EXPECT_EQ(stock_.Match(Picture()), CursorShape::kArrow);
}

TEST_F(StockCursorsTest, LeavesAnotherPictureAlone) {
    ASSERT_TRUE(stock_.Add(Save(Picture(), "arrow.png").c_str(), CursorShape::kArrow));
    CursorImage tinted = Picture();
    tinted.rgba[0] = 40;
    EXPECT_FALSE(stock_.Match(tinted).has_value()) << "a game's recoloured arrow is the game's";
    CursorImage reshaped = Picture();
    reshaped.rgba[7] = 255;
    EXPECT_FALSE(stock_.Match(reshaped).has_value());
    CursorImage wider = Picture();
    wider.width = 4;
    wider.height = 1;
    EXPECT_FALSE(stock_.Match(wider).has_value());
}

TEST_F(StockCursorsTest, ReadsAPaletteFileAsTheGameDoes) {
    const std::string file = (folder_ / "palette.png").string();
    SDL_Surface* surface = SDL_CreateSurface(2, 2, SDL_PIXELFORMAT_INDEX8);
    ASSERT_NE(surface, nullptr);
    SDL_Palette* palette = SDL_CreateSurfacePalette(surface);
    const SDL_Color colours[] = {{255, 255, 255, 255}, {0, 0, 0, 128}, {0, 0, 0, 0}};
    ASSERT_TRUE(SDL_SetPaletteColors(palette, colours, 0, 3));
    auto* pixels = static_cast<Uint8*>(surface->pixels);
    pixels[0] = 0, pixels[1] = 1, pixels[surface->pitch] = 2, pixels[surface->pitch + 1] = 2;
    ASSERT_TRUE(SDL_SavePNG(surface, file.c_str())) << SDL_GetError();
    SDL_DestroySurface(surface);
    ASSERT_TRUE(stock_.Add(file.c_str(), CursorShape::kArrow));
    EXPECT_EQ(stock_.Match(Picture()), CursorShape::kArrow);
}

TEST_F(StockCursorsTest, AMissingFileAddsNothing) {
    EXPECT_FALSE(stock_.Add((folder_ / "none.png").c_str(), CursorShape::kArrow));
    EXPECT_FALSE(stock_.Match(Picture()).has_value());
}

}
}
