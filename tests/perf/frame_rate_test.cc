// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/perf/frame_rate.h"
#include "nightcap/perf/vrr.h"

#include <gtest/gtest.h>
#include <sys/stat.h>
#include <unistd.h>

#include <filesystem>
#include <iterator>
#include <string>

#include "../instance/fixtures.h"

namespace nightcap::perf {
namespace {

namespace fs = std::filesystem;
using instance::testing::mode_of;
using instance::testing::put;
using instance::testing::slurp;
using instance::testing::TempDir;

FrameRate fixed(int fps) { return {FrameRate::Mode::kFixed, fps}; }

constexpr FrameRate kDefault{FrameRate::Mode::kClientDefault, 0};
constexpr FrameRate kDisplay{FrameRate::Mode::kDisplay, 0};
constexpr FrameRate kUnlimited{FrameRate::Mode::kUnlimited, 0};

TEST(SavedSettingsCapTest, DisplaySavesTheScreenRefreshRate) {
    EXPECT_EQ(saved_settings_cap(kDisplay, 144), 144);
    EXPECT_EQ(saved_settings_cap(kDisplay, 119.88), 120);
    EXPECT_EQ(saved_settings_cap(kDisplay, 0), std::nullopt);
    EXPECT_EQ(saved_settings_cap(kDefault, 144), std::nullopt);
}

TEST(SavedSettingsCapTest, VrrSavesJustUnderTheRefreshRate) {
    constexpr FrameRate kVrr{FrameRate::Mode::kVrr, 0};
    EXPECT_EQ(saved_settings_cap(kVrr, 120), 117);
    EXPECT_EQ(saved_settings_cap(kVrr, 143.91), 141);
    EXPECT_EQ(saved_settings_cap(kVrr, 0), std::nullopt);
}

TEST(VrrTest, ConnectorsAreNamedAsDesktopsNameThem) {
    EXPECT_EQ(DrmConnectorName(10, 3), "DP-3");
    EXPECT_EQ(DrmConnectorName(11, 1), "HDMI-A-1");
    EXPECT_EQ(DrmConnectorName(14, 1), "eDP-1");
    EXPECT_EQ(DrmConnectorName(99, 1), "Unknown-1");
}

TEST(VrrTest, OnlyADefiniteNoRulesAScreenOut) {
    const std::vector<VrrConnector> mixed{{"DP-2", false}, {"DP-3", true}};
    EXPECT_EQ(VrrScreen(mixed, "DP-3"), VrrScreenState::kCapable);
    EXPECT_EQ(VrrScreen(mixed, "DP-2"), VrrScreenState::kIncapable);
    EXPECT_EQ(VrrScreen(mixed, "Dell"), VrrScreenState::kUnknown);
    EXPECT_EQ(VrrScreen(std::vector<VrrConnector>{{"DP-2", false}}, ""), VrrScreenState::kIncapable);
    EXPECT_EQ(VrrScreen({}, "DP-3"), VrrScreenState::kUnknown);
}

TEST(SavedSettingsCapTest, FixedRatesAreSavedAsAsked) {
    EXPECT_EQ(saved_settings_cap(kDefault), std::nullopt);
    EXPECT_EQ(saved_settings_cap(kDisplay), std::nullopt);
    EXPECT_EQ(saved_settings_cap(fixed(0)), std::nullopt);
    EXPECT_EQ(saved_settings_cap(kUnlimited), kUnlimitedCap);
    EXPECT_EQ(saved_settings_cap(fixed(30)), 30);
    EXPECT_EQ(saved_settings_cap(fixed(60)), 60);
    EXPECT_EQ(saved_settings_cap(fixed(75)), 75);
    EXPECT_EQ(saved_settings_cap(fixed(165)), 165);
    EXPECT_EQ(saved_settings_cap(fixed(240)), 240);
    EXPECT_EQ(saved_settings_cap(fixed(241)), 241);
    EXPECT_EQ(saved_settings_cap(fixed(360)), 360);
}

class SavedSettingsFileTest : public ::testing::Test {
protected:
    fs::path file() const { return temp_.path() / "GlobalBasicSettings_13.xml"; }
    TempDir temp_;
};

TEST_F(SavedSettingsFileTest, ASymlinkedFileIsWrittenThroughAndStaysALink) {
    const fs::path shared = temp_.path() / "shared.xml";
    put(shared, "<roblox>\n<Properties>\n\t<int name=\"FramerateCap\">9999</int>\n</Properties>\n</roblox>");
    fs::create_symlink(shared, file());
    ASSERT_TRUE(write_saved_settings_cap(temp_.path(), 60));
    EXPECT_TRUE(fs::is_symlink(file()));
    EXPECT_EQ(slurp(shared), "<roblox>\n<Properties>\n\t<int name=\"FramerateCap\">60</int>\n</Properties>\n</roblox>");
}

TEST_F(SavedSettingsFileTest, ADanglingLinkIsCreatedAtItsTarget) {
    const fs::path shared = temp_.path() / "shared" / "settings.xml";
    fs::create_symlink(fs::path("shared") / "settings.xml", file());
    ASSERT_TRUE(write_saved_settings_cap(temp_.path(), 144));
    EXPECT_TRUE(fs::is_symlink(file()));
    EXPECT_NE(slurp(shared).find("<int name=\"FramerateCap\">144</int>"), std::string::npos);
}

TEST_F(SavedSettingsFileTest, CreatesPrivateSettingsForAFirstLaunch) {
    const fs::path root = temp_.path() / "Library" / "Roblox";
    const fs::path settings = root / file().filename();
    ASSERT_TRUE(write_saved_settings_cap(root, 300));
    EXPECT_NE(slurp(settings).find("<Item class=\"UserGameSettings\""), std::string::npos);
    EXPECT_NE(slurp(settings).find("<int name=\"FramerateCap\">300</int>"), std::string::npos);
    EXPECT_EQ(mode_of(settings), 0600);
    EXPECT_EQ(std::distance(fs::directory_iterator(root), fs::directory_iterator()), 1);
}

TEST_F(SavedSettingsFileTest, ReplacesTheExistingValueAndKeepsTheRest) {
    const std::string before =
        "<?xml version=\"1.0\"?>\n<roblox>\n<Item class=\"UserGameSettings\">\n<Properties>\n"
        "\t<bool name=\"Fullscreen\">false</bool>\n\t<int name=\"FramerateCap\">60</int>\n"
        "\t<int name=\"GraphicsQuality\">5</int>\n</Properties>\n</Item>\n</roblox>";
    put(file(), before);
    ASSERT_TRUE(write_saved_settings_cap(temp_.path(), 9999));
    std::string expected = before;
    expected.replace(expected.find(">60<") + 1, 2, "9999");
    EXPECT_EQ(slurp(file()), expected);
}

TEST_F(SavedSettingsFileTest, InsertsAsTheFirstPropertyWithLf) {
    put(file(), "<roblox><Properties>\n  <bool name=\"A\">true</bool>\n</Properties></roblox>\n");
    ASSERT_TRUE(write_saved_settings_cap(temp_.path(), 300));
    EXPECT_EQ(slurp(file()),
              "<roblox><Properties>\n  <int name=\"FramerateCap\">300</int>\n  <bool name=\"A\">true</bool>\n"
              "</Properties></roblox>\n");
}

TEST_F(SavedSettingsFileTest, InsertsWithCrLf) {
    put(file(), "<roblox>\r\n<Properties>\r\n\t<bool name=\"A\">true</bool>\r\n</Properties>\r\n</roblox>\r\n");
    ASSERT_TRUE(write_saved_settings_cap(temp_.path(), 300));
    EXPECT_EQ(slurp(file()),
              "<roblox>\r\n<Properties>\r\n\t<int name=\"FramerateCap\">300</int>\r\n\t<bool name=\"A\">true</bool>\r\n"
              "</Properties>\r\n</roblox>\r\n");
}

TEST_F(SavedSettingsFileTest, InsertsWithNoNewline) {
    put(file(), "<roblox><Properties><bool name=\"A\">true</bool></Properties></roblox>");
    ASSERT_TRUE(write_saved_settings_cap(temp_.path(), 300));
    EXPECT_EQ(slurp(file()),
              "<roblox><Properties><int name=\"FramerateCap\">300</int><bool name=\"A\">true</bool></Properties>"
              "</roblox>");
}

TEST_F(SavedSettingsFileTest, InsertsAtTheEndOfTheFile) {
    put(file(), "<Properties>");
    ASSERT_TRUE(write_saved_settings_cap(temp_.path(), 250));
    EXPECT_EQ(slurp(file()), "<Properties><int name=\"FramerateCap\">250</int>");
}

TEST_F(SavedSettingsFileTest, UnclosedElementIsAnError) {
    const std::string before = "<Properties>\n<int name=\"FramerateCap\">60\n</Properties>\n";
    put(file(), before);
    const auto written = write_saved_settings_cap(temp_.path(), 300);
    ASSERT_FALSE(written);
    EXPECT_EQ(written.error().message, "FramerateCap in " + file().string() + " is not closed");
    EXPECT_EQ(slurp(file()), before);
}

TEST_F(SavedSettingsFileTest, MissingPropertiesIsAnError) {
    put(file(), "<roblox></roblox>");
    const auto written = write_saved_settings_cap(temp_.path(), 300);
    ASSERT_FALSE(written);
    EXPECT_EQ(written.error().message, file().string() + " has no Properties section");
}

TEST_F(SavedSettingsFileTest, SameValueIsNotRewritten) {
    put(file(), "<Properties>\n<int name=\"FramerateCap\">300</int>\n</Properties>\n");
    struct stat before{};
    ASSERT_EQ(::stat(file().c_str(), &before), 0);
    ASSERT_TRUE(write_saved_settings_cap(temp_.path(), 300));
    struct stat after{};
    ASSERT_EQ(::stat(file().c_str(), &after), 0);
    EXPECT_EQ(before.st_ino, after.st_ino);
    ASSERT_TRUE(write_saved_settings_cap(temp_.path(), 301));
    ASSERT_EQ(::stat(file().c_str(), &after), 0);
    EXPECT_NE(before.st_ino, after.st_ino);
}

TEST_F(SavedSettingsFileTest, KeepsPermissionBitsAndLeavesNoTempFile) {
    put(file(), "<Properties>\n</Properties>\n");
    fs::permissions(file(), fs::perms::owner_read | fs::perms::owner_write | fs::perms::group_read);
    ASSERT_TRUE(write_saved_settings_cap(temp_.path(), 300));
    EXPECT_EQ(mode_of(file()), 0640u);
    EXPECT_EQ(std::distance(fs::directory_iterator(temp_.path()), fs::directory_iterator()), 1);
}

TEST_F(SavedSettingsFileTest, UnreadableFileIsAReadError) {
    fs::create_directory(file());
    const auto written = write_saved_settings_cap(temp_.path(), 300);
    ASSERT_FALSE(written);
    EXPECT_TRUE(written.error().message.starts_with("cannot read " + file().string() + ": "));
}

TEST_F(SavedSettingsFileTest, UnwritableFolderIsAWriteErrorAndLeavesNothing) {
    if (::geteuid() == 0) GTEST_SKIP() << "root ignores folder permissions";
    const std::string before = "<Properties>\n</Properties>\n";
    put(file(), before);
    fs::permissions(temp_.path(), fs::perms::owner_read | fs::perms::owner_exec);
    const auto written = write_saved_settings_cap(temp_.path(), 300);
    fs::permissions(temp_.path(), fs::perms::owner_all);
    ASSERT_FALSE(written);
    EXPECT_TRUE(written.error().message.starts_with("cannot write " + file().string() + ": "));
    EXPECT_EQ(slurp(file()), before);
    EXPECT_EQ(std::distance(fs::directory_iterator(temp_.path()), fs::directory_iterator()), 1);
}

}
}
