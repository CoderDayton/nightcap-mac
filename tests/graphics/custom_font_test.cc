// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/graphics/custom_font.h"

#include <gtest/gtest.h>

#include <fstream>
#include <nlohmann/json.hpp>

#include "support/scratch.h"

namespace nightcap::graphics {
namespace {

namespace fs = std::filesystem;
using nightcap::test_support::ReadFile;
using nightcap::test_support::ScratchDir;
using nightcap::test_support::WriteFile;

const std::string kComic = std::string("\0\1\0\0", 4) + "comic";
const std::string kPapyrus = "OTTOpapyrus";

class CustomFontTest : public ::testing::Test {
protected:
    void SetUp() override {
        WriteFile(stock() / "BuilderSans-Regular.otf", "stock");
        WriteFile(stock() / "Arimo-Regular.ttf", "stock");
        WriteFile(stock() / "RobloxEmoji.ttf", "stock");
        WriteFile(stock() / "NotoSansJP-Regular.ttf", "stock");
        WriteFile(
            stock() / "families/BuilderSans.json",
            R"({"name": "Builder Sans", "faces": [{"name": "Regular", "weight": 400, "assetId": "rbxasset://fonts/BuilderSans-Regular.otf"}, 7]})");
        WriteFile(stock() / "families/NotoSansJP.json", R"({"name": "Noto", "faces": [{"assetId": "x"}]})");
        WriteFile(stock() / "families/Broken.json", "{not json");
        WriteFile(stock() / "families/NoFaces.json", R"({"name": "none"})");
        WriteFile(picks() / "Comic.TTF", kComic);
        WriteFile(picks() / "Papyrus.otf", kPapyrus);
        WriteFile(picks() / "notes.txt", "not a font");
    }

    fs::path stock() const { return dir_.path() / "Resources/content/fonts"; }
    fs::path picks() const { return dir_.path() / "picks"; }
    fs::path installed() const { return dir_.path() / "custom_font"; }

    ScratchDir dir_;
};

TEST_F(CustomFontTest, FindsTheFirstFontFile) {
    WriteFile(installed() / "notes.txt", "x");
    EXPECT_TRUE(InstalledCustomFont(installed()).empty());
    WriteFile(installed() / "Comic.TTF", kComic);
    EXPECT_EQ(InstalledCustomFont(installed()), installed() / "Comic.TTF");
    EXPECT_TRUE(InstalledCustomFont(dir_.path() / "absent").empty());
}

TEST_F(CustomFontTest, ReplaceableFonts) {
    EXPECT_TRUE(IsReplaceableRobloxFont("BuilderSans-Regular.otf"));
    EXPECT_TRUE(IsReplaceableRobloxFont("Arimo-Regular.TTF"));
    EXPECT_FALSE(IsReplaceableRobloxFont("RobloxEmoji.ttf"));
    EXPECT_FALSE(IsReplaceableRobloxFont("TwemojiMozilla.ttf"));
    EXPECT_FALSE(IsReplaceableRobloxFont("NotoSansJP-Regular.ttf"));
    EXPECT_FALSE(IsReplaceableRobloxFont("BuilderSans.json"));
    EXPECT_FALSE(IsReplaceableRobloxFont("NightcapCustomFont.ttf"));
}

TEST_F(CustomFontTest, InstallReplacesThePreviousPick) {
    ASSERT_TRUE(InstallCustomFont(picks() / "Comic.TTF", installed()));
    const Result<fs::path> second = InstallCustomFont(picks() / "Papyrus.otf", installed());
    ASSERT_TRUE(second) << second.error().message;
    EXPECT_EQ(*second, installed() / "Papyrus.otf");
    EXPECT_EQ(InstalledCustomFont(installed()), installed() / "Papyrus.otf");
    EXPECT_FALSE(fs::exists(installed() / "Comic.TTF"));
    EXPECT_FALSE(fs::exists(installed() / ".incoming"));
    EXPECT_TRUE(fs::exists(picks() / "Papyrus.otf"));
    const Result<fs::path> text = InstallCustomFont(picks() / "notes.txt", installed());
    ASSERT_FALSE(text);
    EXPECT_EQ(text.error().message, "not a .ttf or .otf file: notes.txt");
    EXPECT_EQ(InstalledCustomFont(installed()), installed() / "Papyrus.otf");
    ASSERT_TRUE(RemoveCustomFont(installed()));
    EXPECT_TRUE(InstalledCustomFont(installed()).empty());
}

TEST_F(CustomFontTest, InstallChecksTheContent) {
    WriteFile(picks() / "Fake.ttf", "<html>");
    EXPECT_FALSE(InstallCustomFont(picks() / "Fake.ttf", installed()));
    WriteFile(picks() / "Huge.ttf", kComic);
    fs::resize_file(picks() / "Huge.ttf", kMaximumCustomFontBytes + 1);
    const Result<fs::path> huge = InstallCustomFont(picks() / "Huge.ttf", installed());
    ASSERT_FALSE(huge);
    EXPECT_NE(huge.error().message.find("larger than 32 MiB"), std::string::npos);
    EXPECT_TRUE(InstalledCustomFont(installed()).empty());
}

TEST_F(CustomFontTest, OverlayPointsRobloxFontsAtThePick) {
    const fs::path out = dir_.path() / "overlay";
    const Result<CustomFontOverlay> built = BuildCustomFontOverlay(picks() / "Comic.TTF", stock(), out);
    ASSERT_TRUE(built) << built.error().message;
    EXPECT_EQ(built->root, out);
    EXPECT_EQ(built->fonts_linked, 2u);
    EXPECT_EQ(built->families_rewritten, 1u);
    const fs::path fonts = out / "content/fonts";
    EXPECT_EQ(ReadFile(fonts / "NightcapCustomFont.ttf"), kComic);
    EXPECT_EQ(fs::read_symlink(fonts / "Arimo-Regular.ttf"), "NightcapCustomFont.ttf");
    EXPECT_EQ(ReadFile(fonts / "BuilderSans-Regular.otf"), kComic);
    EXPECT_FALSE(fs::exists(fonts / "RobloxEmoji.ttf"));
    EXPECT_FALSE(fs::exists(fonts / "NotoSansJP-Regular.ttf"));
    EXPECT_FALSE(fs::exists(fonts / "families/NotoSansJP.json"));
    EXPECT_FALSE(fs::exists(fonts / "families/Broken.json"));
    const nlohmann::json family = nlohmann::json::parse(ReadFile(fonts / "families/BuilderSans.json"));
    EXPECT_EQ(family["name"], "Builder Sans");
    EXPECT_EQ(family["faces"][0]["assetId"], "rbxasset://fonts/NightcapCustomFont.ttf");
    EXPECT_EQ(family["faces"][0]["weight"], 400);
    EXPECT_EQ(family["faces"][1], 7);
}

TEST_F(CustomFontTest, RebuildDropsWhatLeftTheStockAndKeepsItsCopy) {
    const fs::path out = dir_.path() / "overlay";
    ASSERT_TRUE(BuildCustomFontOverlay(picks() / "Comic.TTF", stock(), out));
    fs::remove(stock() / "Arimo-Regular.ttf");
    WriteFile(picks() / "Comic.TTF", std::string("\0\1\0\0", 4) + "changed");
    ASSERT_TRUE(BuildCustomFontOverlay(picks() / "Papyrus.otf", stock(), out));
    EXPECT_FALSE(fs::exists(fs::symlink_status(out / "content/fonts/Arimo-Regular.ttf")));
    EXPECT_FALSE(fs::exists(out / "content/fonts/NightcapCustomFont.ttf"));
    EXPECT_EQ(ReadFile(out / "content/fonts/BuilderSans-Regular.otf"), kPapyrus);
}

TEST_F(CustomFontTest, MissingFontFails) {
    const Result<CustomFontOverlay> built = BuildCustomFontOverlay(picks() / "Absent.ttf", stock(), dir_.path() / "o");
    ASSERT_FALSE(built);
    EXPECT_NE(built.error().message.find("no font file at"), std::string::npos);
}

TEST_F(CustomFontTest, LaunchBuildsAnOverlayOnlyForAPick) {
    const fs::path root = dir_.path() / "custom_font_overlay";
    const auto none = PrepareCustomFontOverlay(installed(), stock(), root);
    ASSERT_TRUE(none);
    EXPECT_FALSE(none->has_value());
    EXPECT_FALSE(fs::exists(root));
    ASSERT_TRUE(InstallCustomFont(picks() / "Comic.TTF", installed()));
    const auto first = PrepareCustomFontOverlay(installed(), stock(), root);
    ASSERT_TRUE(first && first->has_value());
    EXPECT_EQ((*first)->root.parent_path(), root);
    EXPECT_EQ(ReadFile((*first)->root / "content/fonts/Arimo-Regular.ttf"), kComic);
    ASSERT_TRUE(InstallCustomFont(picks() / "Papyrus.otf", installed()));
    const auto second = PrepareCustomFontOverlay(installed(), stock(), root);
    ASSERT_TRUE(second && second->has_value());
    EXPECT_NE((*second)->root, (*first)->root);
    EXPECT_FALSE(fs::exists((*first)->root));
    EXPECT_EQ(ReadFile((*second)->root / "content/fonts/Arimo-Regular.ttf"), kPapyrus);
    EXPECT_EQ(ReadFile((*second)->root / "content/fonts/NightcapCustomFont.otf"), kPapyrus);
}

TEST_F(CustomFontTest, LaunchReusesTheOverlayUntilTheFontOrStockChanges) {
    const fs::path root = dir_.path() / "custom_font_overlay";
    ASSERT_TRUE(InstallCustomFont(picks() / "Comic.TTF", installed()));
    const auto first = PrepareCustomFontOverlay(installed(), stock(), root);
    ASSERT_TRUE(first && first->has_value());
    WriteFile((*first)->root / "kept", "x");
    const auto again = PrepareCustomFontOverlay(installed(), stock(), root);
    ASSERT_TRUE(again && again->has_value());
    EXPECT_EQ((*again)->root, (*first)->root);
    EXPECT_EQ((*again)->fonts_linked, 2u);
    EXPECT_EQ((*again)->families_rewritten, 1u);
    EXPECT_TRUE(fs::exists((*again)->root / "kept"));
    WriteFile(stock() / "Gotham-Regular.otf", "stock");
    const auto changed = PrepareCustomFontOverlay(installed(), stock(), root);
    ASSERT_TRUE(changed && changed->has_value());
    EXPECT_NE((*changed)->root, (*first)->root);
    EXPECT_EQ((*changed)->fonts_linked, 3u);
    EXPECT_FALSE(fs::exists((*first)->root));
    std::size_t entries = 0;
    for ([[maybe_unused]] const auto& entry : fs::directory_iterator(root)) ++entries;
    EXPECT_EQ(entries, 2u);
}

TEST_F(CustomFontTest, AFailedBuildLeavesNothingBehind) {
    const fs::path root = dir_.path() / "custom_font_overlay";
    ASSERT_TRUE(InstallCustomFont(picks() / "Comic.TTF", installed()));
    const fs::path font = InstalledCustomFont(installed());
    fs::permissions(font, fs::perms::none);
    if (std::ifstream(font).good()) GTEST_SKIP() << "running with permission to read any file";
    const auto failed = PrepareCustomFontOverlay(installed(), stock(), root);
    fs::permissions(font, fs::perms::owner_read | fs::perms::owner_write);
    ASSERT_FALSE(failed);
    std::size_t entries = 0;
    for ([[maybe_unused]] const auto& entry : fs::directory_iterator(root)) ++entries;
    EXPECT_EQ(entries, 0u);
}

}
}
