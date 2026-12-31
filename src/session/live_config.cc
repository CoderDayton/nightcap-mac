// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/live_config.h"

#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <fstream>
#include <optional>
#include <sstream>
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
    std::string_view key;
    bool (*same)(const Settings&, const Settings&);
    void (*take)(Settings&, const Settings&);
};

// The setting at the end of a path of members, from Settings down.
template <auto... kPath>
constexpr LiveKey Field(std::string_view key) {
    return {
        key, [](const Settings& a, const Settings& b) { return (a.*....*kPath) == (b.*....*kPath); },
        [](Settings& to, const Settings& from) { (to.*....*kPath) = (from.*....*kPath); }};
}

using Discord = config::DiscordRpcSettings;
using DiscordText = decltype(Discord::text);
using DiscordImages = decltype(Discord::images);

const LiveKey kLive[] = {
    Field<&Settings::input, &config::InputSettings::system_cursor>("input.system_cursor"),
    Field<&Settings::input, &config::InputSettings::controller_deadzone>("input.controller_deadzone"),
    Field<&Settings::input, &config::InputSettings::anti_afk>("input.anti_afk"),
    Field<&Settings::performance, &config::PerformanceSettings::memory_limit_mb>("performance.memory_limit_mb"),
    Field<&Settings::graphics, &config::GraphicsSettings::sharpness>("graphics.sharpness"),
    Field<&Settings::vr, &config::VrSettings::frame_rate_limit>("vr.frame_rate_limit"),
    Field<&Settings::vr, &config::VrSettings::hand_pose>("vr.hand_pose"),
    Field<&Settings::vr, &config::VrSettings::hand_pitch>("vr.hand_pitch"),
    Field<&Settings::vr, &config::VrSettings::world_scale>("vr.world_scale"),
    Field<&Settings::window, &config::WindowSettings::title>("window.title"),
    Field<&Settings::window, &config::WindowSettings::close_on_leave>("window.close_on_leave"),
    // What presence shows; its on/off switch and app wait for the next start.
    Field<&Settings::discord_rpc, &Discord::show_place_name>("integrations.discord_rpc.show_place_name"),
    Field<&Settings::discord_rpc, &Discord::show_elapsed_time>("integrations.discord_rpc.show_elapsed_time"),
    Field<&Settings::discord_rpc, &Discord::game_status>("integrations.discord_rpc.game_status"),
    Field<&Settings::discord_rpc, &Discord::join_enabled>("integrations.discord_rpc.join.enabled"),
    Field<&Settings::discord_rpc, &Discord::public_servers_only>("integrations.discord_rpc.join.public_servers_only"),
    Field<&Settings::discord_rpc, &Discord::join_button_label>("integrations.discord_rpc.join.button_label"),
    Field<&Settings::discord_rpc, &Discord::text, &DiscordText::title>("integrations.discord_rpc.text.title"),
    Field<&Settings::discord_rpc, &Discord::text, &DiscordText::browsing>("integrations.discord_rpc.text.browsing"),
    Field<&Settings::discord_rpc, &Discord::text, &DiscordText::joining>("integrations.discord_rpc.text.joining"),
    Field<&Settings::discord_rpc, &Discord::text, &DiscordText::playing>("integrations.discord_rpc.text.playing"),
    Field<&Settings::discord_rpc, &Discord::text, &DiscordText::state>("integrations.discord_rpc.text.state"),
    Field<&Settings::discord_rpc, &Discord::text, &DiscordText::unknown_place>(
        "integrations.discord_rpc.text.unknown_place"),
    Field<&Settings::discord_rpc, &Discord::images, &DiscordImages::large>("integrations.discord_rpc.images.large"),
    Field<&Settings::discord_rpc, &Discord::images, &DiscordImages::large_text>(
        "integrations.discord_rpc.images.large_text"),
    Field<&Settings::discord_rpc, &Discord::images, &DiscordImages::small>("integrations.discord_rpc.images.small"),
    Field<&Settings::discord_rpc, &Discord::images, &DiscordImages::small_text>(
        "integrations.discord_rpc.images.small_text"),
};

bool Covers(const LiveKey& live, std::string_view key) { return key == live.key; }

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
        if (!ignored.unknown_key && !ignored.retired) reading.rejected.push_back(ignored.key);
    }
    return reading;
}

}

LaunchConfig LoadAtLaunch(const runtime::Environment& environment, const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    if (!in || in.bad()) {
        LaunchConfig launch{config::Load(environment, path), {}};
        launch.file = launch.loaded.settings;
        return launch;
    }
    // Both from the one text, so a save in between can't land in one and not the other.
    const std::string contents = text.str();
    LaunchConfig launch{config::LoadText(environment, contents), config::LoadText(NoEnvironment{}, contents).settings};
    // Parsed again from the file for an error that names it.
    if (!launch.loaded) launch.loaded = config::Load(environment, path);
    return launch;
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
        // Catches a save made after the game read the file and before the watch began.
        Reload();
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

Result<std::unique_ptr<LiveConfig>> LiveConfig::Start(std::filesystem::path path, const Settings& launched,
                                                      const Settings& file, Apply apply) {
    Result<std::unique_ptr<FileWatch>> watch = FileWatch::Create(path);
    if (!watch) return fail(watch.error().message);
    auto state = std::make_unique<State>();
    state->stop = UniqueFd(::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK));
    if (state->stop.get() < 0) return fail("no eventfd");
    state->file = std::move(path);
    state->current = launched;
    state->seen = file;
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
