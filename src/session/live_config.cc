// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/live_config.h"

#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <optional>
#include <string_view>
#include <thread>

#include "nightcap/base/fd.h"
#include "nightcap/config/load.h"
#include "nightcap/session/overlay_config.h"

namespace nightcap::session {
namespace {

using config::Settings;

constexpr int kSettleMs = 50;

struct LiveKey {
  // A config key, or a whole section when it ends in '.'.
  std::string_view key;
  bool (*same)(const Settings&, const Settings&);
  void (*take)(Settings&, const Settings&);
};

template <auto kSection, auto kField>
constexpr LiveKey Field(std::string_view key) {
  return {key, [](const Settings& a, const Settings& b) { return a.*kSection.*kField == b.*kSection.*kField; },
          [](Settings& to, const Settings& from) { to.*kSection.*kField = from.*kSection.*kField; }};
}

const LiveKey kLive[] = {
    Field<&Settings::input, &config::InputSettings::controller_deadzone>("input.controller_deadzone"),
    Field<&Settings::performance, &config::PerformanceSettings::memory_limit_mb>("performance.memory_limit_mb"),
    Field<&Settings::performance, &config::PerformanceSettings::gamemode>("performance.gamemode"),
    Field<&Settings::graphics, &config::GraphicsSettings::sharpness>("graphics.sharpness"),
    Field<&Settings::graphics, &config::GraphicsSettings::sharpen_without_upscaler>(
        "graphics.sharpen_without_upscaler"),
    Field<&Settings::vr, &config::VrSettings::frame_rate_limit>("vr.frame_rate_limit"),
    Field<&Settings::vr, &config::VrSettings::hand_pose>("vr.hand_pose"),
    Field<&Settings::vr, &config::VrSettings::hand_pitch>("vr.hand_pitch"),
    Field<&Settings::vr, &config::VrSettings::world_scale>("vr.world_scale"),
    Field<&Settings::window, &config::WindowSettings::title>("window.title"),
    // Presence keeps the app it connected as and its on/off switch until the next start.
    {"integrations.discord_rpc.",
     [](const Settings& a, const Settings& b) { return config::SameDiscordDisplay(a.discord_rpc, b.discord_rpc); },
     [](Settings& to, const Settings& from) {
       config::DiscordRpcSettings next = from.discord_rpc;
       next.enabled = to.discord_rpc.enabled;
       next.app = to.discord_rpc.app;
       next.application_id = to.discord_rpc.application_id;
       to.discord_rpc = std::move(next);
     }},
};

bool Covers(const LiveKey& live, std::string_view key) {
  return live.key.ends_with('.') ? key.starts_with(live.key) && config::GameFollowsLive(key) : key == live.key;
}

class NoEnvironment final : public runtime::Environment {
 public:
  std::optional<std::string> Get(std::string_view) const override { return std::nullopt; }
};

struct Reading {
  Settings settings;
  std::vector<std::string> rejected;
};

std::optional<Reading> Read(const std::filesystem::path& file) {
  config::LoadResult loaded = config::Load(NoEnvironment{}, file);
  if (!loaded) {
    std::fprintf(stderr, "  [config] changes not applied: %s\n", loaded.error.c_str());
    return std::nullopt;
  }
  Reading reading{std::move(loaded.settings), {}};
  for (const config::IgnoredKey& ignored : loaded.ignored) {
    if (!ignored.unknown_key) reading.rejected.push_back(ignored.key);
  }
  return reading;
}

}

bool FollowsLive(std::string_view key) {
  return std::ranges::any_of(kLive, [key](const LiveKey& live) { return Covers(live, key); });
}

bool SameLive(const Settings& a, const Settings& b) {
  return std::ranges::all_of(kLive, [&](const LiveKey& live) { return live.same(a, b); });
}

Settings FollowLive(Settings current, const Settings& seen, const Settings& read,
                    const std::vector<std::string>& rejected) {
  for (const LiveKey& live : kLive) {
    if (live.same(seen, read)) continue;
    if (std::ranges::any_of(rejected, [&](const std::string& key) { return Covers(live, key); })) continue;
    live.take(current, read);
  }
  return current;
}

struct LiveConfig::State {
  std::filesystem::path file;
  Settings current;
  Settings seen;
  Apply apply;
  std::unique_ptr<FileWatch> watch;
  UniqueFd stop;
  std::thread thread;

  void Reload() {
    std::optional<Reading> read = Read(file);
    if (!read) return;
    Settings next = FollowLive(current, seen, read->settings, read->rejected);
    // A refused value stays as last seen, so fixing it counts as a change.
    for (const LiveKey& live : kLive) {
      for (const std::string& key : read->rejected) {
        if (Covers(live, key)) live.take(read->settings, seen);
      }
    }
    seen = std::move(read->settings);
    for (const std::string& key : read->rejected) std::fprintf(stderr, "  [config] %s not applied\n", key.c_str());
    if (SameLive(current, next)) return;
    apply(current, next);
    current = std::move(next);
  }

  void Run() {
    pollfd ends[2] = {{watch->fd(), POLLIN, 0}, {stop.get(), POLLIN, 0}};
    for (;;) {
      if (::poll(ends, 2, -1) < 0) {
        if (errno == EINTR) continue;
        return;
      }
      if (ends[1].revents != 0) return;
      if (!watch->Drain()) continue;
      // A save may land as several writes; read once they settle.
      if (::poll(&ends[1], 1, kSettleMs) > 0) return;
      watch->Drain();
      Reload();
    }
  }
};

LiveConfig::LiveConfig(std::unique_ptr<State> state) : state_(std::move(state)) {}

LiveConfig::~LiveConfig() {
  const std::uint64_t one = 1;
  if (::write(state_->stop.get(), &one, sizeof one) < 0) std::perror("  [config] stop");
  if (state_->thread.joinable()) state_->thread.join();
}

Result<std::unique_ptr<LiveConfig>> LiveConfig::Start(std::filesystem::path file, const Settings& launched,
                                                      Apply apply) {
  Result<std::unique_ptr<FileWatch>> watch = FileWatch::Create(file);
  if (!watch) return fail(watch.error().message);
  auto state = std::make_unique<State>();
  state->stop = UniqueFd(::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK));
  if (state->stop.get() < 0) return fail("no eventfd");
  state->file = std::move(file);
  state->current = launched;
  state->seen = launched;
  if (std::optional<Reading> read = Read(state->file)) state->seen = std::move(read->settings);
  state->apply = std::move(apply);
  state->watch = std::move(*watch);
  State* raw = state.get();
  try {
    state->thread = std::thread([raw] { raw->Run(); });
  } catch (const std::system_error& error) {
    return fail(std::string("cannot start the config thread: ") + error.what());
  }
  return std::unique_ptr<LiveConfig>(new LiveConfig(std::move(state)));
}

}
