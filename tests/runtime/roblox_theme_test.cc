// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/runtime/roblox_theme.h"

#include <gtest/gtest.h>
#include <unistd.h>

#define JSON_NOEXCEPTION 1
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace nightcap::runtime {
namespace {

namespace fs = std::filesystem;

class RobloxThemeTest : public ::testing::Test {
protected:
    void SetUp() override {
        dir_ = fs::path(::testing::TempDir()) / ("roblox_theme_" + std::to_string(getpid()));
        fs::remove_all(dir_);
        fs::create_directories(dir_);
    }
    void TearDown() override { fs::remove_all(dir_); }

    fs::path Storage(const nlohmann::ordered_json& storage) {
        const fs::path file = dir_ / "appStorage.json";
        std::ofstream(file) << storage.dump();
        return file;
    }
    static nlohmann::ordered_json Account(const nlohmann::json& themes) {
        return {{"AuthenticatedTheme", "light"}, {"DeviceLevelTheme", themes.dump()}, {"UserId", "42"}, {"Zeta", 1}};
    }
    nlohmann::ordered_json Read() {
        std::ifstream in(dir_ / "appStorage.json");
        return nlohmann::ordered_json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
    }

    fs::path dir_;
};

TEST_F(RobloxThemeTest, ReadsTheSignedInAccountsChoice) {
    EXPECT_EQ(ReadGameTheme(Storage(Account({{"42", "dark"}, {"7", "light"}}))), GameTheme::kDark);
    EXPECT_EQ(ReadGameTheme(Storage(Account({{"42", "light"}}))), GameTheme::kLight);
    EXPECT_EQ(ReadGameTheme(Storage(Account({{"42", "systemDark"}}))), GameTheme::kSystem);
    EXPECT_EQ(ReadGameTheme(Storage(Account({{"42", "systemLight"}}))), GameTheme::kSystem);
}

TEST_F(RobloxThemeTest, NoChoiceReadsAsNone) {
    EXPECT_EQ(ReadGameTheme(dir_ / "missing.json"), std::nullopt);
    EXPECT_EQ(ReadGameTheme(Storage(Account({{"7", "dark"}}))), std::nullopt);
    EXPECT_EQ(ReadGameTheme(Storage({{"DeviceLevelTheme", R"({"42":"dark"})"}})), std::nullopt);
    EXPECT_EQ(ReadGameTheme(Storage(Account({{"42", "purple"}}))), std::nullopt);
    EXPECT_EQ(ReadGameTheme(Storage({{"UserId", "42"}, {"DeviceLevelTheme", "{not json"}})), std::nullopt);
}

TEST_F(RobloxThemeTest, WritingChangesOnlyTheAccountsEntry) {
    const fs::path file = Storage(Account({{"42", "light"}, {"7", "light"}}));
    ASSERT_TRUE(WriteGameTheme(file, GameTheme::kDark, false));
    const nlohmann::ordered_json written = Read();
    EXPECT_EQ(nlohmann::json::parse(written["DeviceLevelTheme"].get<std::string>()),
              (nlohmann::json{{"42", "dark"}, {"7", "light"}}));
    EXPECT_EQ(written["AuthenticatedTheme"], "light");
    EXPECT_EQ(written["Zeta"], 1);
    EXPECT_EQ(written.begin().key(), "AuthenticatedTheme");
}

TEST_F(RobloxThemeTest, SystemIsSavedWithTheDesktopsCurrentLook) {
    const fs::path file = Storage(Account({{"42", "light"}}));
    ASSERT_TRUE(WriteGameTheme(file, GameTheme::kSystem, true));
    EXPECT_EQ(nlohmann::json::parse(Read()["DeviceLevelTheme"].get<std::string>())["42"], "systemDark");
    ASSERT_TRUE(WriteGameTheme(file, GameTheme::kSystem, false));
    EXPECT_EQ(nlohmann::json::parse(Read()["DeviceLevelTheme"].get<std::string>())["42"], "systemLight");
}

TEST_F(RobloxThemeTest, AFirstChoiceIsAddedForTheAccount) {
    const fs::path file = Storage({{"UserId", "42"}});
    ASSERT_TRUE(WriteGameTheme(file, GameTheme::kLight, false));
    EXPECT_EQ(ReadGameTheme(file), GameTheme::kLight);
}

TEST_F(RobloxThemeTest, WritingNeedsASignedInAccount) {
    EXPECT_FALSE(WriteGameTheme(Storage({{"DeviceLevelTheme", "{}"}}), GameTheme::kDark, false));
    EXPECT_FALSE(WriteGameTheme(dir_ / "missing.json", GameTheme::kDark, false));
}

TEST(ThemeSyncTest, AChangeMadeInGameIsTakenIntoTheSetting) {
    const auto plan = PlanThemeSync(GameTheme::kLight, GameTheme::kDark, GameTheme::kLight);
    ASSERT_TRUE(plan);
    EXPECT_EQ(plan->theme, GameTheme::kDark);
    EXPECT_TRUE(plan->write_setting);
    EXPECT_FALSE(plan->write_game);
}

TEST(ThemeSyncTest, AChangeMadeInSettingsIsWrittenToTheGame) {
    const auto plan = PlanThemeSync(GameTheme::kDark, GameTheme::kLight, GameTheme::kLight);
    ASSERT_TRUE(plan);
    EXPECT_EQ(plan->theme, GameTheme::kDark);
    EXPECT_FALSE(plan->write_setting);
    EXPECT_TRUE(plan->write_game);
}

TEST(ThemeSyncTest, TheGameWinsTheFirstSync) {
    const auto plan = PlanThemeSync(GameTheme::kLight, GameTheme::kDark, std::nullopt);
    ASSERT_TRUE(plan);
    EXPECT_EQ(plan->theme, GameTheme::kDark);
    EXPECT_TRUE(plan->write_setting);
    EXPECT_FALSE(plan->write_game);
}

TEST(ThemeSyncTest, FollowingTheAccountTakesTheGamesChoice) {
    const auto plan = PlanThemeSync(std::nullopt, GameTheme::kSystem, GameTheme::kDark);
    ASSERT_TRUE(plan);
    EXPECT_EQ(plan->theme, GameTheme::kSystem);
    EXPECT_TRUE(plan->write_setting);
    EXPECT_FALSE(plan->write_game);
}

TEST(ThemeSyncTest, NothingChangedWritesNothing) {
    const auto plan = PlanThemeSync(GameTheme::kDark, GameTheme::kDark, GameTheme::kDark);
    ASSERT_TRUE(plan);
    EXPECT_EQ(plan->theme, GameTheme::kDark);
    EXPECT_FALSE(plan->write_setting);
    EXPECT_FALSE(plan->write_game);
}

TEST(ThemeSyncTest, WithNoChoiceInGameTheSettingIsWritten) {
    const auto plan = PlanThemeSync(GameTheme::kLight, std::nullopt, std::nullopt);
    ASSERT_TRUE(plan);
    EXPECT_EQ(plan->theme, GameTheme::kLight);
    EXPECT_FALSE(plan->write_setting);
    EXPECT_TRUE(plan->write_game);
    EXPECT_FALSE(PlanThemeSync(std::nullopt, std::nullopt, GameTheme::kDark));
}

TEST_F(RobloxThemeTest, TheLastSyncedThemeRoundTrips) {
    const fs::path file = dir_ / "theme-sync";
    EXPECT_EQ(ReadSyncedTheme(file), std::nullopt);
    ASSERT_TRUE(WriteSyncedTheme(file, GameTheme::kSystem));
    EXPECT_EQ(ReadSyncedTheme(file), GameTheme::kSystem);
    std::ofstream(file) << "nonsense";
    EXPECT_EQ(ReadSyncedTheme(file), std::nullopt);
}

TEST(GameThemeNameTest, NamesMatchTheSettingsValues) {
    EXPECT_EQ(GameThemeName(GameTheme::kLight), "light");
    EXPECT_EQ(GameThemeName(GameTheme::kDark), "dark");
    EXPECT_EQ(GameThemeName(GameTheme::kSystem), "system");
}

}  // namespace
}  // namespace nightcap::runtime
