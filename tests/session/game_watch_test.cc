// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/game_watch.h"

#include <gtest/gtest.h>
#include <unistd.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "nightcap/session/server_history.h"

namespace nightcap::session {
namespace {

namespace fs = std::filesystem;
using Kind = GameEvent::Kind;

class GameWatchTest : public ::testing::Test {
protected:
    void SetUp() override {
        dir_ = fs::path(::testing::TempDir()) / ("game_watch_" + std::to_string(getpid()));
        fs::remove_all(dir_);
        fs::create_directories(dir_ / "logs");
        options_.settings.discord_rpc.enabled = false;
        options_.state_root = dir_;
        options_.cache_root = dir_;
        options_.log_folder = dir_ / "logs";
        options_.overlays = false;
        options_.hooks.open_link = [this](std::string link) { calls_.push_back("open " + link); };
        options_.hooks.in_game = [this](bool in) { calls_.push_back(in ? "in" : "out"); };
        options_.hooks.playing = [this] { calls_.push_back("playing"); };
        options_.hooks.close_after_leaving = [this] { calls_.push_back("close"); };
    }
    void TearDown() override { fs::remove_all(dir_); }

    static GameEvent Joining() { return {.kind = Kind::kJoining, .place_id = 1818, .job_id = "0c1d-2e"}; }
    static GameEvent Left() { return {.kind = Kind::kLeft, .by_player = true}; }

    fs::path dir_;
    GameWatchOptions options_;
    std::vector<std::string> calls_;
};

TEST_F(GameWatchTest, TellsTheClientAboutEachStepAndSavesTheServer) {
    const auto watch = GameWatch::Start(options_);
    watch->On({.kind = Kind::kJoinRequest, .place_id = 1818, .public_server = true});
    watch->On(Joining());
    EXPECT_TRUE(ReadServerHistory(ServerHistoryFile(dir_)).empty());
    watch->On({.kind = Kind::kPlaying});
    watch->On(Left());

    EXPECT_EQ(calls_, (std::vector<std::string>{"in", "playing", "out"}));
    const ServerList saved = ReadServerHistory(ServerHistoryFile(dir_));
    ASSERT_EQ(saved.size(), 1u);
    EXPECT_EQ(saved[0].place_id, 1818);
    EXPECT_EQ(saved[0].job_id, "0c1d-2e");
    EXPECT_TRUE(saved[0].public_server);
}

TEST_F(GameWatchTest, ClosesAfterLeavingOnceTheSettingIsTurnedOn) {
    const auto watch = GameWatch::Start(options_);
    watch->On(Joining());
    watch->On(Left());
    EXPECT_EQ(calls_, (std::vector<std::string>{"in", "out"}));

    config::Settings after = options_.settings;
    after.window.close_on_leave = true;
    watch->Apply(options_.settings, after);
    watch->On(Joining());
    watch->On({.kind = Kind::kLeft});
    EXPECT_EQ(calls_.back(), "out") << "a teleport is not the player leaving";
    watch->On(Joining());
    watch->On(Left());
    EXPECT_EQ(calls_.back(), "close");
}

TEST_F(GameWatchTest, KeepsNoHistoryWhenItIsOff) {
    options_.settings.launcher.server_history = 0;
    const auto watch = GameWatch::Start(options_);
    watch->On(Joining());
    watch->On({.kind = Kind::kPlaying});
    watch->On(Left());
    EXPECT_FALSE(fs::exists(ServerHistoryFile(dir_)));
    EXPECT_FALSE(fs::exists(PlayTimeFile(dir_)));
}

TEST_F(GameWatchTest, SavesTheTimePlayedWhenTheClientEndsTheProcess) {
    const auto watch = GameWatch::Start(options_);
    watch->On(Joining());
    watch->On({.kind = Kind::kPlaying});
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    GameWatch::SavePlayTime();
    const PlayTimes played = ReadPlayTime(PlayTimeFile(dir_));
    ASSERT_TRUE(played.contains(1818));
    EXPECT_GE(played.at(1818).seconds, 1);
}

TEST_F(GameWatchTest, WorksWithoutAnyHooks) {
    options_.hooks = {};
    options_.settings.window.close_on_leave = true;
    const auto watch = GameWatch::Start(options_);
    watch->On({.kind = Kind::kJoinFailed});
    watch->On(Joining());
    watch->On({.kind = Kind::kPlaying});
    watch->On(Left());
    EXPECT_EQ(ReadServerHistory(ServerHistoryFile(dir_)).size(), 1u);
}

}
}
