// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/live_config.h"

#include <gtest/gtest.h>

#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "nightcap/config/key_table.h"
#include "support/scratch.h"

namespace nightcap::session {
namespace {

using test_support::WriteFile;

TEST(FollowLive, FollowsExactlyTheKeysTheLauncherCallsLive) {
  int live = 0;
  for (const config::KeyInfo& key : config::ConfigKeys()) {
    EXPECT_EQ(FollowsLive(key.path), config::GameFollowsLive(key.path)) << key.path;
    live += FollowsLive(key.path) ? 1 : 0;
  }
  EXPECT_GT(live, 10);
  EXPECT_FALSE(FollowsLive("integrations.discord_rpc.enabled"));
}

TEST(FollowLive, TakesOnlyTheLiveSettingsTheFileChanged) {
  config::Settings seen;
  config::Settings read = seen;
  read.input.controller_deadzone = 12;
  read.window.title = "Mine";
  read.graphics.render_scale = 50;
  read.network.use_system_proxy = true;
  config::Settings current;
  current.performance.memory_limit_mb = 4096;  // from the environment; the file left it alone

  const config::Settings next = FollowLive(current, seen, read, {});
  EXPECT_EQ(next.input.controller_deadzone, 12);
  EXPECT_EQ(next.window.title, "Mine");
  EXPECT_EQ(next.performance.memory_limit_mb, 4096);
  EXPECT_EQ(next.graphics.render_scale, current.graphics.render_scale);
  EXPECT_FALSE(next.network.use_system_proxy);
  EXPECT_FALSE(SameLive(current, next));
}

TEST(FollowLive, ARejectedKeyKeepsItsValue) {
  config::Settings seen;
  seen.graphics.sharpness = 40;
  config::Settings read;  // sharpness fell back to its default: the file's value was refused
  read.vr.world_scale = 150;
  config::Settings current = seen;
  const config::Settings next = FollowLive(current, seen, read, {"graphics.sharpness"});
  EXPECT_EQ(next.graphics.sharpness, 40);
  EXPECT_EQ(next.vr.world_scale, 150);
}

TEST(FollowLive, DiscordFollowsWhatItShowsButNotItsSwitchOrApp) {
  config::Settings seen;
  config::Settings read = seen;
  read.discord_rpc.enabled = false;
  read.discord_rpc.app = config::DiscordApp::kRoblox;
  EXPECT_TRUE(SameLive(seen, FollowLive(seen, seen, read, {})));

  read.discord_rpc.text.playing = "In {place_name}";
  const config::Settings next = FollowLive(seen, seen, read, {});
  EXPECT_EQ(next.discord_rpc.text.playing, "In {place_name}");
  EXPECT_TRUE(next.discord_rpc.enabled);
  EXPECT_EQ(next.discord_rpc.app, config::DiscordApp::kNightcap);

  EXPECT_EQ(FollowLive(seen, seen, read, {"integrations.discord_rpc.text.playing"}).discord_rpc.text.playing,
            seen.discord_rpc.text.playing);
}

class LiveConfigTest : public ::testing::Test {
 protected:
  std::filesystem::path File() const { return scratch_.path() / "nightcap/config.yaml"; }
  void Write(std::string_view text) const { WriteFile(File(), text); }

  std::unique_ptr<LiveConfig> Start(const config::Settings& launched) {
    auto started = LiveConfig::Start(File(), launched, [this](const config::Settings&, const config::Settings& after) {
      const std::lock_guard guard(lock_);
      applied_.push_back(after);
      changed_.notify_all();
    });
    EXPECT_TRUE(started) << (started ? "" : started.error().message);
    return started ? std::move(*started) : nullptr;
  }

  std::optional<config::Settings> Next(std::chrono::milliseconds within) {
    std::unique_lock guard(lock_);
    if (!changed_.wait_for(guard, within, [this] { return taken_ < applied_.size(); })) return std::nullopt;
    return applied_[taken_++];
  }

  test_support::ScratchDir scratch_;
  std::mutex lock_;
  std::condition_variable changed_;
  std::vector<config::Settings> applied_;
  std::size_t taken_ = 0;
};

TEST_F(LiveConfigTest, AppliesALiveChangeAndSkipsTheRest) {
  Write("version: 1\n");
  const std::unique_ptr<LiveConfig> live = Start({});
  ASSERT_NE(live, nullptr);

  Write("version: 1\ngraphics:\n  render_scale: 50\n");
  EXPECT_FALSE(Next(std::chrono::milliseconds(400))) << "a restart-only setting was applied";

  Write("version: 1\ngraphics:\n  render_scale: 50\ninput:\n  controller_deadzone: 15\n");
  const std::optional<config::Settings> after = Next(std::chrono::seconds(3));
  ASSERT_TRUE(after);
  EXPECT_EQ(after->input.controller_deadzone, 15);
  EXPECT_EQ(after->graphics.render_scale, config::GraphicsSettings{}.render_scale);

  Write("version: 1\ninput: [\n");
  EXPECT_FALSE(Next(std::chrono::milliseconds(400))) << "a broken file was applied";
}

TEST_F(LiveConfigTest, StopsPromptly) {
  Write("version: 1\n");
  std::unique_ptr<LiveConfig> live = Start({});
  ASSERT_NE(live, nullptr);
  const auto begin = std::chrono::steady_clock::now();
  live.reset();
  EXPECT_LT(std::chrono::steady_clock::now() - begin, std::chrono::seconds(1));
}

}  // namespace
}  // namespace nightcap::session
