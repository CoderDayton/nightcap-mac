// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/runtime/cli/options.h"

#include <gtest/gtest.h>

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace nightcap::runtime {
namespace {

CommandLineParseResult Parse(std::vector<const char*> arguments) {
    arguments.insert(arguments.begin(), "nightcap");
    return ParseCommandLine(static_cast<int>(arguments.size()), arguments.data());
}

TEST(CommandLineTest, NoArgumentsRunsTheInstalledClient) {
    const CommandLineParseResult result = Parse({});
    ASSERT_TRUE(result) << result.error;
    EXPECT_EQ(result.options.mode, CommandMode::kRun);
    EXPECT_EQ(result.options.executable_index, -1);
    EXPECT_TRUE(result.options.link.empty());
}

TEST(CommandLineTest, HelpAndVersionStopParsing) {
    EXPECT_EQ(Parse({"--help", "--bogus"}).options.mode, CommandMode::kHelp);
    EXPECT_EQ(Parse({"-h"}).options.mode, CommandMode::kHelp);
    EXPECT_EQ(Parse({"--version"}).options.mode, CommandMode::kVersion);
}

TEST(CommandLineTest, LauncherAndSettingsMustBeAlone) {
    const CommandLineParseResult launcher = Parse({"--launcher"});
    EXPECT_EQ(launcher.options.mode, CommandMode::kLauncher);
    EXPECT_EQ(launcher.options.launcher_page, LauncherPage::kHome);
    const CommandLineParseResult settings = Parse({"--settings"});
    EXPECT_EQ(settings.options.mode, CommandMode::kLauncher);
    EXPECT_EQ(settings.options.launcher_page, LauncherPage::kSettings);
    EXPECT_FALSE(Parse({"--settings", "--headless"}));
    EXPECT_FALSE(Parse({"--launcher", "--play"}));
}

TEST(CommandLineTest, DesktopSetupTakesOnlyItsTwoOptions) {
    const CommandLineParseResult both = Parse({"--add-to-app-menu", "--open-roblox-links"});
    ASSERT_TRUE(both) << both.error;
    EXPECT_EQ(both.options.mode, CommandMode::kDesktopSetup);
    EXPECT_TRUE(both.options.add_to_app_menu);
    EXPECT_TRUE(both.options.open_roblox_links);
    const CommandLineParseResult links = Parse({"--open-roblox-links"});
    EXPECT_EQ(links.options.mode, CommandMode::kDesktopSetup);
    EXPECT_FALSE(links.options.add_to_app_menu);
    EXPECT_FALSE(Parse({"--open-roblox-links", "--headless"}));
    EXPECT_FALSE(Parse({"--add-to-app-menu", "roblox-player:1+launchmode:play"}));
    EXPECT_FALSE(Parse({"--play", "--add-to-app-menu"}));
    EXPECT_FALSE(StartsInLauncher(links.options));
}

TEST(CommandLineTest, OnlyAPlainStartOpensTheLauncher) {
    EXPECT_TRUE(StartsInLauncher(Parse({}).options));
    for (const std::vector<const char*>& game :
         {std::vector<const char*>{"--play"},
          {"--vr"},
          {"--no-vr"},
          {"--headless"},
          {"--windowed"},
          {"--graphics", "opengl"},
          {"--profile", "/tmp/p"},
          {"--continue"},
          {"--system-root", "/r"},
          {"roblox-player:1+launchmode:play"},
          {"/app/RobloxPlayer"},
          {"--launcher"},
          {"--version"}}) {
        const CommandLineParseResult parsed = Parse(game);
        ASSERT_TRUE(parsed) << game.front() << ": " << parsed.error;
        EXPECT_FALSE(StartsInLauncher(parsed.options)) << game.front();
    }
}

TEST(CommandLineTest, StudiosMcpProgramGetsItsOwnArguments) {
    EXPECT_EQ(Parse({"--studio-mcp"}).options.mode, CommandMode::kStudioMcp);
    const CommandLineParseResult own = Parse({"--studio-mcp", "--help", "--anything"});
    ASSERT_TRUE(own) << own.error;
    EXPECT_EQ(own.options.mode, CommandMode::kStudioMcp);
    EXPECT_FALSE(StartsInLauncher(own.options));
    EXPECT_FALSE(Parse({"--studio", "--studio-mcp"}));
}

TEST(CommandLineTest, StudioStartsTheInstalledStudioAlone) {
    const CommandLineParseResult studio = Parse({"--studio"});
    ASSERT_TRUE(studio) << studio.error;
    EXPECT_TRUE(studio.options.studio);
    EXPECT_EQ(studio.options.executable_index, -1);
    EXPECT_FALSE(StartsInLauncher(studio.options));
    EXPECT_TRUE(Parse({"--studio", "--graphics", "opengl"}));
    EXPECT_FALSE(Parse({"--studio", "--play"}));
    EXPECT_FALSE(Parse({"--studio", "roblox-player:1+launchmode:play"}));
    EXPECT_FALSE(Parse({"--studio", "/app/RobloxStudio"}));
    EXPECT_FALSE(Parse({"--launcher", "--studio"}));
}

TEST(CommandLineTest, TheBrowsersSignInLinkOpensStudio) {
    const char* link = "roblox-studio-auth:/?code=c&state=s";
    const CommandLineParseResult sign_in = Parse({link});
    ASSERT_TRUE(sign_in) << sign_in.error;
    EXPECT_TRUE(sign_in.options.studio);
    EXPECT_EQ(sign_in.options.link, link);
    EXPECT_EQ(sign_in.options.link_index, 1) << "the login code is wiped from argv by this index";
    EXPECT_FALSE(StartsInLauncher(sign_in.options));
    EXPECT_TRUE(Parse({"--studio", link}));
    EXPECT_FALSE(Parse({"--play", link}));
    EXPECT_FALSE(Parse({"--studio", "--place-id", "1", "--universe-id", "2", link}));
}

TEST(CommandLineTest, TheWebsitesEditLinkOpensThePlaceInStudio) {
    const char* link = "roblox-studio:1+launchmode:edit+task:EditPlace+placeId:1+universeId:2";
    const CommandLineParseResult edit = Parse({link});
    ASSERT_TRUE(edit) << edit.error;
    EXPECT_TRUE(edit.options.studio);
    EXPECT_EQ(edit.options.place_id, 1);
    EXPECT_EQ(edit.options.universe_id, 2);
    EXPECT_TRUE(edit.options.link.empty());
    EXPECT_EQ(edit.options.link_index, 1) << "the ticket is wiped from argv by this index";
    EXPECT_FALSE(StartsInLauncher(edit.options));
    EXPECT_FALSE(Parse({"--play", link}));
    EXPECT_FALSE(Parse({"--studio", "--place-id", "3", "--universe-id", "4", link}));
    EXPECT_FALSE(Parse({"roblox-studio:1"}));
}

TEST(CommandLineTest, StudioTakesOnePlaceFile) {
    const CommandLineParseResult place = Parse({"--studio", "/home/u/My Place.rbxl"});
    ASSERT_TRUE(place) << place.error;
    EXPECT_EQ(place.options.place, "/home/u/My Place.rbxl");
    EXPECT_EQ(place.options.executable_index, -1);
    EXPECT_FALSE(StartsInLauncher(place.options));
    EXPECT_EQ(Parse({"--studio", "b.RBXLX"}).options.place, (std::filesystem::current_path() / "b.RBXLX").string());
    EXPECT_FALSE(Parse({"--studio", "/home/u/model.rbxm"}));
    EXPECT_FALSE(Parse({"--studio", "/a.rbxl", "/b.rbxl"}));
}

TEST(CommandLineTest, StudioTakesAPublishedPlace) {
    const CommandLineParseResult place = Parse({"--studio", "--place-id", "920587237", "--universe-id", "383310974"});
    ASSERT_TRUE(place) << place.error;
    EXPECT_EQ(place.options.place_id, 920587237);
    EXPECT_EQ(place.options.universe_id, 383310974);
    EXPECT_FALSE(StartsInLauncher(place.options));
    EXPECT_FALSE(Parse({"--studio", "--place-id", "1"}));
    EXPECT_FALSE(Parse({"--place-id", "1", "--universe-id", "2"}));
    EXPECT_FALSE(Parse({"--studio", "--place-id", "1x", "--universe-id", "2"}));
    EXPECT_FALSE(Parse({"--studio", "--place-id", "0", "--universe-id", "2"}));
    EXPECT_FALSE(Parse({"--studio", "--place-id", "1", "--universe-id", "2", "/a.rbxl"}));
}

TEST(CommandLineTest, OptionsStopAtTheExecutable) {
    const CommandLineParseResult result =
        Parse({"--continue", "--headless", "--system-root", "/root", "/app/RobloxPlayer", "--headless", "x"});
    ASSERT_TRUE(result) << result.error;
    EXPECT_TRUE(result.options.continue_unbound);
    EXPECT_EQ(result.options.window_mode, WindowMode::kHeadless);
    EXPECT_EQ(result.options.system_root, "/root");
    EXPECT_EQ(result.options.executable_index, 5);
}

TEST(CommandLineTest, TakesALinkPositionallyOrByOption) {
    const CommandLineParseResult positional = Parse({"--headless", "roblox-player:1+launchmode:play"});
    ASSERT_TRUE(positional) << positional.error;
    EXPECT_EQ(positional.options.link, "roblox-player:1+launchmode:play");
    EXPECT_EQ(positional.options.link_index, 2);
    EXPECT_EQ(positional.options.executable_index, -1);
    const CommandLineParseResult option = Parse({"--launch-uri", "roblox://experiences/start?placeId=1"});
    ASSERT_TRUE(option) << option.error;
    EXPECT_EQ(option.options.link_index, 2);
}

TEST(CommandLineTest, RejectsWhatCannotRun) {
    EXPECT_FALSE(Parse({"--bogus"}));
    EXPECT_FALSE(Parse({"--system-root"}));
    EXPECT_FALSE(Parse({"--graphics", "vulkan"}));
    EXPECT_FALSE(Parse({"--headless", "--windowed"}));
    EXPECT_FALSE(Parse({"--launch-uri", "https://www.roblox.com/"}));
    EXPECT_FALSE(Parse({"--launch-uri", "roblox:a", "roblox:b"}));
    EXPECT_FALSE(Parse({"roblox-player:1", "/app/RobloxPlayer"}));
    EXPECT_FALSE(Parse({"--child"}));
    EXPECT_FALSE(Parse({"--child", "roblox-player:1"}));
    EXPECT_TRUE(Parse({"--child", "/app/RobloxPlayer"}));
}

TEST(CommandLineTest, ScrubsTheLinkFromArgv) {
    std::string link = "roblox-player:1+gameinfo:ticket";
    std::string name = "nightcap";
    std::vector<char*> argv = {name.data(), link.data(), nullptr};
    const CommandLineParseResult result = ParseCommandLine(2, argv.data());
    ASSERT_TRUE(result) << result.error;
    ScrubCommandLineLaunchArguments(result.options, 2, argv.data());
    EXPECT_EQ(std::strlen(argv[1]), 0U);
    EXPECT_EQ(result.options.link, "roblox-player:1+gameinfo:ticket");
}

TEST(CommandLineTest, AppliesGraphicsAndWindowChoices) {
    const CommandLineParseResult result = Parse({"--graphics", "opengl", "--windowed"});
    ASSERT_TRUE(result) << result.error;
    std::string error;
    ASSERT_TRUE(ApplyCommandLineEnvironment(result.options, &error)) << error;
    EXPECT_STREQ(std::getenv("NIGHTCAP_METAL"), "0");
    EXPECT_STREQ(std::getenv("NIGHTCAP_HEADLESS"), "0");
    unsetenv("NIGHTCAP_METAL");
    unsetenv("NIGHTCAP_HEADLESS");
}

TEST(CommandLineTest, VrFlagsSetTheModeForOneLaunch) {
    EXPECT_FALSE(Parse({"--vr", "--no-vr"}));
    for (const auto& [flag, mode] : {std::pair{"--vr", "on"}, std::pair{"--no-vr", "off"}}) {
        const CommandLineParseResult result = Parse({flag});
        ASSERT_TRUE(result) << result.error;
        std::string error;
        ASSERT_TRUE(ApplyCommandLineEnvironment(result.options, &error)) << error;
        EXPECT_STREQ(std::getenv("NIGHTCAP_VR"), mode);
        unsetenv("NIGHTCAP_VR");
    }
}

TEST(CommandLineTest, ProfileNamesAnAbsoluteTraceFile) {
    EXPECT_FALSE(Parse({"--profile"}));
    const CommandLineParseResult result = Parse({"--profile", "trace.json", "/app/RobloxPlayer"});
    ASSERT_TRUE(result) << result.error;
    EXPECT_EQ(result.options.executable_index, 3);
    std::string error;
    ASSERT_TRUE(ApplyCommandLineEnvironment(result.options, &error)) << error;
    const char* trace = std::getenv("NIGHTCAP_PROFILE_TRACE");
    ASSERT_NE(trace, nullptr);
    EXPECT_EQ(trace[0], '/');
    EXPECT_TRUE(std::string(trace).ends_with("/trace.json"));

    CommandLineOptions child;
    child.child = true;
    ASSERT_TRUE(ApplyCommandLineEnvironment(child, &error)) << error;
    EXPECT_EQ(std::getenv("NIGHTCAP_PROFILE_TRACE"), nullptr);
}

}
}
