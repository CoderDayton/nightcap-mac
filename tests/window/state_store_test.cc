// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "window/state_store.h"

#include <gtest/gtest.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <string>

namespace nightcap::window {
namespace {

namespace fs = std::filesystem;

class StateStoreTest : public ::testing::Test {
protected:
    void SetUp() override {
        std::string pattern = (fs::temp_directory_path() / "nightcap_state_XXXXXX").string();
        ASSERT_NE(mkdtemp(pattern.data()), nullptr);
        root_ = pattern;
    }
    void TearDown() override {
        std::error_code error;
        fs::remove_all(root_, error);
    }
    void Write(const fs::path& path, const std::string& text) { std::ofstream(path) << text; }

    fs::path root_;
};

WindowPlacement Sample() {
    WindowPlacement placement;
    placement.size = PixelSize{1440, 900};
    placement.position = ScreenPoint{-1440, 120};
    return placement;
}

TEST_F(StateStoreTest, AMissingFileIsNotAnError) {
    const auto loaded = LoadPlacement(root_ / "window-state.json");
    ASSERT_TRUE(loaded) << loaded.error().message;
    EXPECT_FALSE(loaded->has_value());
}

TEST_F(StateStoreTest, WritesTheCompactSortedFormatPrivately) {
    WindowPlacement state = Sample();
    state.sized_for = PixelSize{1280, 720};
    const fs::path path = root_ / "state" / "window-state.json";
    ASSERT_TRUE(StorePlacement(path, state));
    EXPECT_EQ(EncodePlacement(state),
              R"({"configured":{"height":720,"width":1280},"fullscreen":false,"maximized":false,"schema_version":1,)"
              R"("windowed":{"has_position":true,"height":900,"width":1440,"x":-1440,"y":120}})");
    struct stat info{};
    ASSERT_EQ(::stat(path.c_str(), &info), 0);
    EXPECT_EQ(info.st_mode & 0777, 0600U);
    ASSERT_EQ(::stat(path.parent_path().c_str(), &info), 0);
    EXPECT_EQ(info.st_mode & 0777, 0700U);
    const auto loaded = LoadPlacement(path);
    ASSERT_TRUE(loaded && *loaded);
    EXPECT_EQ(**loaded, state);
}

TEST_F(StateStoreTest, ModesRoundTripThroughTheTwoFlagsOnDisk) {
    WindowPlacement state = Sample();
    for (const WindowMode mode : {WindowMode::kWindowed, WindowMode::kMaximized, WindowMode::kFullscreen}) {
        state.mode = mode;
        const auto decoded = DecodePlacement(EncodePlacement(state));
        ASSERT_TRUE(decoded) << decoded.error().message;
        EXPECT_EQ(*decoded, state);
    }
    const auto both = DecodePlacement(
        R"({"fullscreen":true,"maximized":true,"schema_version":1,"windowed":{"has_position":false,"height":720,"width":1280}})");
    ASSERT_TRUE(both);
    EXPECT_EQ(both->mode, WindowMode::kFullscreen);
}

TEST_F(StateStoreTest, StateWithoutAConfiguredSizeStillLoads) {
    const fs::path path = root_ / "window-state.json";
    Write(
        path,
        R"({"fullscreen":true,"maximized":false,"schema_version":1,"windowed":{"has_position":false,"height":720,"width":1280}})");
    const auto loaded = LoadPlacement(path);
    ASSERT_TRUE(loaded && *loaded) << (loaded ? "" : loaded.error().message);
    EXPECT_EQ((*loaded)->mode, WindowMode::kFullscreen);
    EXPECT_FALSE((*loaded)->sized_for.has_value());
    EXPECT_FALSE(SavedSizeFits(**loaded, PixelSize{1280, 720}));
}

TEST_F(StateStoreTest, TheSavedSizeAppliesOnlyUnderTheSameConfiguredSize) {
    WindowPlacement state = Sample();
    state.sized_for = PixelSize{1280, 720};
    EXPECT_TRUE(SavedSizeFits(state, PixelSize{1280, 720}));
    EXPECT_FALSE(SavedSizeFits(state, PixelSize{1920, 1080}));
}

TEST_F(StateStoreTest, MaximizeWaitsForTheStartupConstraints) {
    WindowPlacement state;
    EXPECT_EQ(LaunchLayoutFor(state), LaunchLayout::kAsCreated);
    state.mode = WindowMode::kMaximized;
    EXPECT_EQ(LaunchLayoutFor(state), LaunchLayout::kMaximizeOnceSized);
    state.mode = WindowMode::kFullscreen;
    EXPECT_EQ(LaunchLayoutFor(state), LaunchLayout::kCreateFullscreen);
}

TEST_F(StateStoreTest, RejectsMalformedAndOutOfRangeState) {
    const char* base = R"("fullscreen":false,"maximized":false,"schema_version":1,"windowed":{"has_position":false,)";
    const auto decode = [&](const std::string& tail) { return DecodePlacement(std::string("{") + base + tail); };
    EXPECT_FALSE(DecodePlacement("{oops"));
    EXPECT_FALSE(DecodePlacement("[1]"));
    EXPECT_FALSE(decode(R"("height":720,"width":100000}})"));
    EXPECT_FALSE(decode(R"("height":720,"width":159}})"));
    EXPECT_FALSE(decode(R"("height":119,"width":1280}})"));
    EXPECT_TRUE(decode(R"("height":120,"width":160}})"));
    EXPECT_FALSE(decode(R"("height":720,"width":9223372036854775807}})"));
    EXPECT_FALSE(decode(R"("height":720,"width":1280.5}})"));
    EXPECT_FALSE(decode(R"("height":720,"width":1280},"configured":{"width":"1280","height":720}})"));
    EXPECT_FALSE(DecodePlacement(R"({"fullscreen":false,"maximized":false,"schema_version":1,)"
                                 R"("windowed":{"has_position":true,"height":720,"width":1280}})"));
    EXPECT_FALSE(
        DecodePlacement(R"({"fullscreen":false,"maximized":false,"schema_version":1,)"
                        R"("windowed":{"has_position":true,"height":720,"width":1280,"x":-2147483648,"y":0}})"));
    WindowPlacement zero = Sample();
    zero.sized_for = PixelSize{};
    EXPECT_FALSE(StorePlacement(root_ / "window-state.json", zero));
}

TEST_F(StateStoreTest, RefusesSymlinksAndLeavesTheirTargetAlone) {
    const fs::path target = root_ / "elsewhere.json";
    Write(target, "keep");
    const fs::path link = root_ / "window-state.json";
    fs::create_symlink(target, link);
    EXPECT_FALSE(LoadPlacement(link));
    EXPECT_FALSE(StorePlacement(link, Sample()));
    std::ifstream in(target);
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    EXPECT_EQ(text, "keep");
    EXPECT_TRUE(fs::is_symlink(link));
}

TEST_F(StateStoreTest, TheSaverCoalescesWritesOffTheCallingThreadAndSweepsOrphans) {
    const fs::path path = root_ / "window-state.json";
    Write(root_ / ".window-state.json.tmp.abc123", "stale");
    PlacementSaver saver(path);
    WindowPlacement state = Sample();
    for (int i = 0; i < 50; ++i) {
        state.size.width = 1000 + i;
        saver.Queue(state);
    }
    ASSERT_TRUE(saver.Drain());
    EXPECT_GE(saver.write_count(), 1U);
    EXPECT_LE(saver.write_count(), 50U);
    const auto loaded = LoadPlacement(path);
    ASSERT_TRUE(loaded && *loaded);
    EXPECT_EQ((*loaded)->size.width, 1049);
    EXPECT_FALSE(fs::exists(root_ / ".window-state.json.tmp.abc123"));
    EXPECT_FALSE(saver.TakeError().has_value());
}

TEST_F(StateStoreTest, TheSaverReportsAFailureOnce) {
    const fs::path link = root_ / "window-state.json";
    fs::create_symlink(root_ / "nowhere", link);
    PlacementSaver saver(link);
    saver.Queue(Sample());
    EXPECT_FALSE(saver.Drain());
    const std::optional<Error> failure = saver.TakeError();
    ASSERT_TRUE(failure.has_value());
    EXPECT_NE(failure->message.find("symlink"), std::string::npos);
    EXPECT_FALSE(saver.TakeError().has_value());
}

}
}
