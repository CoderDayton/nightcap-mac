// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QSignalSpy>

#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>

#include "nightcap/instance/channel.h"
#include "nightcap/instance/instance_lock.h"
#include "ui/bridge_fixture.h"

namespace nightcap::ui::testing {
namespace {

namespace fs = std::filesystem;
using test_support::WriteFile;

// A stand-in game is up: the instance lock is held and the channel answers.
struct FakeGame {
  std::optional<instance::InstanceLock> lock;
  std::shared_ptr<instance::Channel> channel;

  void Quit() {
    if (channel) channel->stop();
    channel.reset();
    lock.reset();
  }
};

class AfterPlayTest : public BridgeTest {
 protected:
  void SetUp() override {
    auto dir = instance::InstanceDir::at(root() / "instance");
    ASSERT_TRUE(dir) << dir.error().message;
    dir_.emplace(std::move(*dir));
  }

  fs::path Script(const std::string& name, const std::string& body) {
    const fs::path program = root() / "bin" / name;
    WriteFile(program, "#!/bin/sh\n" + body);
    fs::permissions(program, fs::perms::owner_all);
    return program;
  }

  Backend& StartWith(const std::string& launcher_settings) {
    WriteFile(config_file(), "version: 1\nlauncher:\n" + launcher_settings);
    Script("nightcap", "exit 0\n");
    const fs::path args = root() / "launcher-args";
    const fs::path launcher = Script("nightcap_launcher", "for a in \"$@\"; do echo \"$a\"; done > '" +
                                                              args.string() + ".tmp' && mv '" + args.string() +
                                                              ".tmp' '" + args.string() + "'\n");
    Backend& backend = Start([&](BackendOptions& options) {
      options.game_program = root() / "bin" / "nightcap";
      options.launcher_program = launcher;
      options.running = *dir_;
    });
    backend.set_game_end_poll(std::chrono::milliseconds(50));
    return backend;
  }

  void StartGame(FakeGame& game) {
    auto lock = instance::InstanceLock::acquire(dir_->lock_path());
    ASSERT_TRUE(lock && lock->owned());
    game.lock.emplace(std::move(*lock));
    auto channel = instance::Channel::start(*dir_, {});
    ASSERT_TRUE(channel) << channel.error().message;
    game.channel = std::move(*channel);
  }

  // Play, then the game window shows.
  void PlayUntilShown(Backend& backend) {
    backend.launch()->play(false);
    ASSERT_TRUE(backend.launch()->starting());
    backend.launch()->Shown();
  }

  std::string LauncherArgs() const {
    std::ifstream in(root() / "launcher-args");
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
  }

  std::optional<instance::InstanceDir> dir_;
};

TEST_F(AfterPlayTest, CloseWithReopenLeavesALauncherWaitingForTheGame) {
  Backend& backend = StartWith("  after_play: close\n  reopen_after_game: true\n");
  QSignalSpy shown(&backend, &Backend::gameShown);
  PlayUntilShown(backend);
  ASSERT_EQ(shown.count(), 1);
  EXPECT_EQ(shown.at(0).at(0).toString(), QStringLiteral("close"));
  ASSERT_TRUE(WaitFor([&] { return fs::exists(root() / "launcher-args"); }));
  EXPECT_EQ(LauncherArgs(), "--after-game\n");
}

TEST_F(AfterPlayTest, CloseAloneLeavesNothingBehind) {
  Backend& backend = StartWith("  after_play: close\n");
  QSignalSpy shown(&backend, &Backend::gameShown);
  PlayUntilShown(backend);
  ASSERT_EQ(shown.count(), 1);
  EXPECT_EQ(shown.at(0).at(0).toString(), QStringLiteral("close"));
  QTest::qWait(300);
  EXPECT_FALSE(fs::exists(root() / "launcher-args"));
}

TEST_F(AfterPlayTest, MinimizeWithReopenShowsTheLauncherOnceTheGameEnds) {
  Backend& backend = StartWith("  after_play: minimize\n  reopen_after_game: true\n");
  FakeGame game;
  StartGame(game);
  QSignalSpy shown(&backend, &Backend::gameShown);
  QSignalSpy ended(&backend, &Backend::gameEnded);
  PlayUntilShown(backend);
  ASSERT_EQ(shown.count(), 1);
  EXPECT_EQ(shown.at(0).at(0).toString(), QStringLiteral("minimize"));
  QTest::qWait(400);
  EXPECT_EQ(ended.count(), 0) << "the game is still up";
  game.Quit();
  ASSERT_TRUE(WaitFor([&] { return ended.count() == 1; }, 5000));
  QTest::qWait(300);
  EXPECT_EQ(ended.count(), 1);
  EXPECT_FALSE(fs::exists(root() / "launcher-args"));
}

TEST_F(AfterPlayTest, ReopenWaitsOutARestartsGap) {
  Backend& backend = StartWith("  after_play: minimize\n  reopen_after_game: true\n");
  FakeGame game;
  StartGame(game);
  QSignalSpy ended(&backend, &Backend::gameEnded);
  PlayUntilShown(backend);
  QTest::qWait(150);
  game.Quit();
  QTest::qWait(60);
  StartGame(game);
  QTest::qWait(500);
  EXPECT_EQ(ended.count(), 0) << "the restart's gap counted as the end";
  game.Quit();
  EXPECT_TRUE(WaitFor([&] { return ended.count() == 1; }, 5000));
}

TEST_F(AfterPlayTest, MinimizeAloneNeverReopens) {
  Backend& backend = StartWith("  after_play: minimize\n");
  FakeGame game;
  StartGame(game);
  QSignalSpy ended(&backend, &Backend::gameEnded);
  PlayUntilShown(backend);
  game.Quit();
  QTest::qWait(600);
  EXPECT_EQ(ended.count(), 0);
}

TEST_F(AfterPlayTest, KeepShowsTheGameClosedSoonAfterItEnds) {
  Backend& backend = StartWith("  after_play: keep\n");
  FakeGame game;
  StartGame(game);
  QSignalSpy ended(&backend, &Backend::gameEnded);
  PlayUntilShown(backend);
  RestartController* restart = backend.restart();
  restart->probe();
  ASSERT_TRUE(WaitFor([&] { return restart->running(); }));
  game.Quit();
  EXPECT_TRUE(WaitFor([&] { return !restart->running(); }, 1500)) << "the launcher still shows the game running";
  EXPECT_EQ(ended.count(), 0) << "keep never raises the launcher";
}

TEST_F(AfterPlayTest, StopGameAsksTheRunningGameToQuit) {
  Backend& backend = StartWith("  after_play: minimize\n");
  auto lock = instance::InstanceLock::acquire(dir_->lock_path());
  ASSERT_TRUE(lock && lock->owned());
  std::optional<instance::InstanceLock> held(std::move(*lock));
  instance::ChannelOptions options;
  options.on_quit = [&held] { held.reset(); };
  auto channel = instance::Channel::start(*dir_, std::move(options));
  ASSERT_TRUE(channel) << channel.error().message;
  RestartController* restart = backend.restart();
  restart->probe();
  ASSERT_TRUE(WaitFor([&] { return restart->running(); }));
  restart->stop();
  EXPECT_TRUE(WaitFor([&] { return !restart->running() && !restart->stopping(); }, 5000));
  EXPECT_TRUE(restart->error().isEmpty()) << restart->error().toStdString();
  (*channel)->stop();
}

}
}
