// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "window/theme_cursor.h"

#include <dlfcn.h>
#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <string>
#include <vector>

namespace nightcap::window {
namespace {

class ThemeCursorTest : public ::testing::Test {
protected:
    void SetUp() override {
        if (dlopen("libXcursor.so.1", RTLD_LAZY) == nullptr) GTEST_SKIP() << "no libXcursor";
        std::string pattern = (std::filesystem::temp_directory_path() / "theme-cursor-XXXXXX").string();
        ASSERT_NE(::mkdtemp(pattern.data()), nullptr);
        folder_ = pattern;
        std::filesystem::create_directories(folder_ / "Test/cursors");
        ::setenv("XCURSOR_PATH", folder_.c_str(), 1);
    }
    void TearDown() override {
        if (!folder_.empty()) std::filesystem::remove_all(folder_);
    }

    // An Xcursor file with one square picture per size, each filled with `pixel`.
    void Save(const char* name, std::initializer_list<std::uint32_t> sizes, std::uint32_t pixel) {
        constexpr std::uint32_t kImage = 0xfffd0002;
        const auto count = static_cast<std::uint32_t>(sizes.size());
        std::vector<std::uint32_t> words{0x72756358, 16, 0x10000, count};
        std::uint32_t at = 16 + count * 12;
        for (const std::uint32_t size : sizes) {
            words.insert(words.end(), {kImage, size, at});
            at += 36 + size * size * 4;
        }
        for (const std::uint32_t size : sizes) {
            words.insert(words.end(), {36, kImage, size, 1, size, size, size / 2, 1, 0});
            words.insert(words.end(), std::size_t{size} * size, pixel);
        }
        std::ofstream file(folder_ / "Test/cursors" / name, std::ios::binary);
        file.write(reinterpret_cast<const char*>(words.data()), static_cast<std::streamsize>(words.size() * 4));
    }

    std::filesystem::path folder_;
};

TEST_F(ThemeCursorTest, ReadsTheDesktopsSizeAndSharperOnesForScaledScreens) {
    Save("grab", {8, 16, 24}, 0x80400000);
    const std::vector<CursorImage> images = LoadThemeCursor({"Test", 8}, {"grab"});
    ASSERT_EQ(images.size(), 3U);
    EXPECT_EQ(images[0].width, 8U);
    EXPECT_EQ(images[0].hot_x, 4U);
    EXPECT_EQ(images[1].width, 16U);
    EXPECT_EQ(images[2].width, 24U);
    EXPECT_EQ(std::vector<std::uint8_t>(images[0].rgba.begin(), images[0].rgba.begin() + 4),
              (std::vector<std::uint8_t>{128, 0, 0, 128}));
}

TEST_F(ThemeCursorTest, TakesTheOlderNameWhenTheThemeLacksTheFirst) {
    Save("openhand", {8}, 0xffffffff);
    EXPECT_EQ(LoadThemeCursor({"Test", 8}, {"grab", "openhand"}).size(), 1U);
    EXPECT_TRUE(LoadThemeCursor({"Test", 8}, {"grabbing"}).empty());
}

}
}
