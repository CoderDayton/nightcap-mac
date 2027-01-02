// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/game_watch.h"

#include <malloc.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <optional>
#include <utility>

#include "nightcap/session/game_server.h"
#include "nightcap/session/server_history.h"
#ifdef NIGHTCAP_HAS_DISCORD_RPC
#include "nightcap/session/discord_presence.h"
#include "nightcap/session/game_status.h"
#endif
#ifdef NIGHTCAP_HAS_SERVER_INFO_OVERLAY
#include "nightcap/overlay/editor.h"
#include "nightcap/session/overlay_text.h"
#include "nightcap/session/server_info_overlay.h"
#endif

namespace nightcap::session {
namespace {

using Kind = GameEvent::Kind;

const char* event_name(Kind kind) {
    switch (kind) {
    case Kind::kJoinRequest: return "join request";
    case Kind::kJoining: return "joining";
    case Kind::kServer: return "server";
    case Kind::kPlaying: return "playing";
    case Kind::kLeft: return "left";
    case Kind::kJoinFailed: return "join failed";
    }
    return "?";
}

std::int64_t unix_now() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

// The servers played on and the time spent there. The log's thread, the location lookup and the exit all reach it.
class PlayRecord {
public:
    PlayRecord(const config::LauncherSettings& settings, const std::filesystem::path& state_root)
        : history_file_(ServerHistoryFile(state_root)), keep_(static_cast<std::size_t>(settings.server_history)) {
        if (settings.play_time && settings.server_history > 0) play_time_file_ = PlayTimeFile(state_root);
    }

    void On(const GameEvent& event);
    void SetRegion(const std::string& region);
    // Saves the time played so far, every PlayClock::kSaveEvery; called per client log line.
    void Tick();
    void StopClock();

    std::optional<std::string> LinkAfterFailedJoin() {
        const std::lock_guard guard(lock_);
        return PlaceLinkAfterFailedJoin(request_);
    }
    PastServer joined() {
        const std::lock_guard guard(lock_);
        return joined_;
    }

private:
    void SaveLap(const std::optional<PlayClock::Lap>& lap);

    const std::filesystem::path history_file_;
    const std::size_t keep_;
    std::filesystem::path play_time_file_;
    std::mutex lock_;
    // The join request says how the client asked to get in; the join that follows names the server.
    GameEvent request_;
    PastServer joined_;
    bool history_written_ = false;
    // The join's own server is known; until then a location found is the last server's.
    bool server_known_ = false;
    PlayClock clock_;
    std::atomic<bool> clock_running_{false};
};

void PlayRecord::SaveLap(const std::optional<PlayClock::Lap>& lap) {
    if (!lap || play_time_file_.empty()) return;
    const Result<void> added = AddPlayTime(play_time_file_, lap->place_id, lap->seconds, unix_now());
    if (!added) std::fprintf(stderr, "[nightcap] play time: %s\n", added.error().message.c_str());
}

void PlayRecord::Tick() {
    if (!clock_running_.load(std::memory_order_relaxed)) return;
    const std::lock_guard guard(lock_);
    SaveLap(clock_.Due(std::chrono::steady_clock::now()));
}

void PlayRecord::StopClock() {
    const std::lock_guard guard(lock_);
    SaveLap(clock_.Stop(std::chrono::steady_clock::now()));
    clock_running_ = false;
}

void PlayRecord::SetRegion(const std::string& region) {
    const std::lock_guard guard(lock_);
    if (!server_known_) return;
    joined_.region = region;
    if (!history_written_) return;
    const Result<void> written = UpdateServerHistory(history_file_, [&](ServerList& list) {
        for (PastServer& server : list) {
            if (server.place_id == joined_.place_id && server.job_id == joined_.job_id) server.region = region;
        }
    });
    if (!written) std::fprintf(stderr, "[nightcap] server history: %s\n", written.error().message.c_str());
}

void PlayRecord::On(const GameEvent& event) {
    const std::lock_guard guard(lock_);
    const auto now = std::chrono::steady_clock::now();
    switch (event.kind) {
    case Kind::kJoinRequest: request_ = event; return;
    case Kind::kJoining:
        // A teleport starts a join without leaving first.
        SaveLap(clock_.Stop(now));
        clock_running_ = false;
        history_written_ = false;
        server_known_ = false;
        joined_ = {
            .place_id = event.place_id,
            .job_id = event.job_id,
            .public_server = request_.public_server,
            .join_type = request_.join_type,
            .access_code = request_.access_code,
            .link_code = request_.link_code};
        request_ = {};
        return;
    case Kind::kServer: server_known_ = true; return;
    case Kind::kPlaying: break;
    // A failed or ended join's codes must not reach the next join, which may log no request of its own.
    // A failed join leaves the player where they were, so only leaving stops the clock.
    case Kind::kJoinFailed: request_ = {}; return;
    case Kind::kLeft:
        request_ = {};
        SaveLap(clock_.Stop(now));
        clock_running_ = false;
        return;
    }
    if (!play_time_file_.empty()) {
        SaveLap(clock_.Start(joined_.place_id, now));
        clock_running_ = clock_.running();
    }
    if (keep_ == 0 || joined_.place_id <= 0) return;
    history_written_ = true;
    PastServer server = joined_;
    server.last_played = unix_now();
    const Result<void> saved =
        UpdateServerHistory(history_file_, [&](ServerList& list) { AddServer(list, server, keep_); });
    if (!saved) std::fprintf(stderr, "[nightcap] server history: %s\n", saved.error().message.c_str());
}

}

struct GameWatch::State {
    explicit State(GameWatchOptions from)
        : options(std::move(from)),
          record(options.settings.launcher, options.state_root),
          close_on_leave(options.settings.window.close_on_leave) {}

    GameWatchOptions options;
    PlayRecord record;
    std::atomic<bool> close_on_leave;
#ifdef NIGHTCAP_HAS_SERVER_INFO_OVERLAY
    std::unique_ptr<overlay::KeysOverlay> keys;
    std::unique_ptr<ServerInfoOverlay> server_info;

    void StartOverlays();
#endif
#ifdef NIGHTCAP_HAS_DISCORD_RPC
    std::unique_ptr<discord::Presence> discord;
    discord::Launch launch;

    void StartDiscord();
    void ShowOnDiscord(const GameEvent& event);
#endif
    // Only the tail's thread reads lines.
    GameEventReader events;
    ClientLogTail tail;
};

namespace {

std::atomic<GameWatch*> g_watch{nullptr};
// Held while another thread uses the watch, and while it is taken away.
std::mutex g_watch_use;
}

#ifdef NIGHTCAP_HAS_SERVER_INFO_OVERLAY
void GameWatch::State::StartOverlays() {
    OverlayOptions wanted;
    wanted.stack = overlay::Stack::Create(options.state_root / "overlay.json");
    wanted.settings = options.settings.overlay;
    wanted.config_file = options.config_file;
    wanted.font_folder = options.font_folder;
    wanted.geo_cache_file = options.cache_root / "geo.json";
    const ServerList played = ReadServerHistory(ServerHistoryFile(options.state_root));
    const auto known = std::ranges::find_if(played, [](const PastServer& server) { return !server.region.empty(); });
    if (known != played.end()) wanted.last_place = known->region;
#ifdef NIGHTCAP_HAS_ONLINE_LOOKUPS
    network::HttpOptions geo_http = options.http;
    geo_http.body_limit = kLongestServerList;
    auto http = std::make_shared<network::HttpClient>(std::move(geo_http));
    wanted.fetch = [http](const std::string& url, const std::atomic<bool>& cancel) -> Result<std::string> {
        network::HttpResult got = http->Get(url, &cancel);
        if (!got) return fail(network::DescribeHttpError(got.error()));
        return std::move(got->body);
    };
#endif
    auto editor = std::make_shared<overlay::Editor>(wanted.stack, MakeTextDrawer(options.font_folder), &KeyName);
    // A font of its own: its thread draws while edit mode does.
    keys = std::make_unique<overlay::KeysOverlay>(wanted.stack, MakeTextDrawer(options.font_folder));
    wanted.on_settings = [editor, this](const config::OverlaySettings& now) {
        editor->SetKey(static_cast<std::uint32_t>(now.edit_key));
        keys->Apply(KeysFrom(now));
    };
    wanted.on_place = [this](const std::string& place) { record.SetRegion(place); };
    server_info = std::make_unique<ServerInfoOverlay>(std::move(wanted));
    editor->SetControls(server_info->Controls());
    overlay::SetEditor(std::move(editor));
    server_info->Start();
}
#endif

#ifdef NIGHTCAP_HAS_DISCORD_RPC
void GameWatch::State::StartDiscord() {
    discord::PresenceOptions presence;
    presence.settings = options.settings.discord_rpc;
    presence.http = options.http;
    auto started = discord::Presence::start(std::move(presence));
    if (started) {
        discord = std::move(*started);
    } else {
        std::fprintf(stderr, "[nightcap] Discord off: %s\n", started.error().message.c_str());
    }
}

void GameWatch::State::ShowOnDiscord(const GameEvent& event) {
    using discord::Phase;
    switch (event.kind) {
    case Kind::kJoining: {
        const PastServer joined = record.joined();
        launch = {};
        launch.place_id = joined.place_id;
        launch.server_id = joined.job_id;
        launch.private_server = !joined.public_server;
        discord->set(Phase::kJoining, &launch);
        break;
    }
    case Kind::kPlaying: discord->set(Phase::kPlaying, &launch); break;
    case Kind::kLeft: discord->set(Phase::kBrowsing, nullptr); break;
    case Kind::kJoinRequest:
    case Kind::kServer:
    case Kind::kJoinFailed: break;
    }
}
#endif

GameWatch::GameWatch(std::unique_ptr<State> state) : state_(std::move(state)) {}

GameWatch::~GameWatch() {
    {
        const std::lock_guard guard(g_watch_use);
        g_watch = nullptr;
    }
    state_->tail.Stop();
#ifdef NIGHTCAP_HAS_SERVER_INFO_OVERLAY
    // Its lookup thread writes to the record, so it goes first.
    state_->server_info.reset();
    state_->keys.reset();
    overlay::SetEditor(nullptr);
#endif
    state_->record.StopClock();
}

void GameWatch::SavePlayTime() {
    if (GameWatch* const watch = g_watch.load(); watch != nullptr) watch->state_->record.StopClock();
}

void GameWatch::ShowServerLocation() {
#ifdef NIGHTCAP_HAS_SERVER_INFO_OVERLAY
    const std::lock_guard guard(g_watch_use);
    GameWatch* const watch = g_watch.load();
    if (watch != nullptr && watch->state_->server_info != nullptr) watch->state_->server_info->ShowPlace();
#endif
}

void GameWatch::Apply(const config::Settings& before, const config::Settings& after) {
    state_->close_on_leave = after.window.close_on_leave;
#ifdef NIGHTCAP_HAS_DISCORD_RPC
    if (state_->discord != nullptr && !config::SameDiscordDisplay(after.discord_rpc, before.discord_rpc)) {
        state_->discord->update(after.discord_rpc);
    }
#else
    (void)before;
#endif
}

void GameWatch::On(const GameEvent& event) {
    const GameWatchHooks& hooks = state_->options.hooks;
    std::string detail;
    if (event.place_id != 0) detail += " place " + std::to_string(event.place_id);
    if (!event.address.empty()) {
        detail += " " + RedactAddress(event.address) + (event.port != 0 ? ":" + std::to_string(event.port) : "");
    }
    std::fprintf(stderr, "[nightcap] game %s%s\n", event_name(event.kind), detail.c_str());
    if (event.kind == Kind::kServer) std::fprintf(stderr, "%s\n", DescribeServerJoin(event).c_str());
    if (JoinLog* const joins = state_->options.joins; joins != nullptr) {
        if (const std::optional<std::string> join = joins->On(event, std::chrono::steady_clock::now())) {
            std::fprintf(stderr, "%s\n", join->c_str());
        }
    }
    if (event.kind == Kind::kJoinFailed && hooks.open_link) {
        if (std::optional<std::string> fallback = state_->record.LinkAfterFailedJoin()) {
            std::fputs("[nightcap] that server is gone, so Nightcap joins the game on another server\n", stderr);
            hooks.open_link(std::move(*fallback));
        }
    }
    if (event.kind == Kind::kJoining || event.kind == Kind::kLeft) {
        if (hooks.in_game) hooks.in_game(event.kind == Kind::kJoining);
        // glibc keeps what the last game freed in its arenas until trimmed.
        malloc_trim(0);
    }
    if (event.kind == Kind::kPlaying && hooks.playing) hooks.playing();
    state_->record.On(event);
    if (state_->close_on_leave && PlayerLeft(event) && hooks.close_after_leaving) {
        std::fputs("[nightcap] left the game, so Nightcap closes (window.close_on_leave)\n", stderr);
        hooks.close_after_leaving();
    }
#ifdef NIGHTCAP_HAS_SERVER_INFO_OVERLAY
    if (state_->server_info != nullptr) state_->server_info->OnGameEvent(event);
    if (state_->keys != nullptr && (event.kind == Kind::kPlaying || event.kind == Kind::kLeft)) {
        state_->keys->SetInGame(event.kind == Kind::kPlaying);
    }
#endif
#ifdef NIGHTCAP_HAS_DISCORD_RPC
    if (state_->discord != nullptr) state_->ShowOnDiscord(event);
#endif
}

std::unique_ptr<GameWatch> GameWatch::Start(GameWatchOptions options) {
    std::unique_ptr<GameWatch> watch(new GameWatch(std::make_unique<State>(std::move(options))));
    State& state = *watch->state_;
#ifdef NIGHTCAP_HAS_SERVER_INFO_OVERLAY
    if (state.options.overlays) state.StartOverlays();
#endif
    g_watch = watch.get();
#ifdef NIGHTCAP_HAS_DISCORD_RPC
    if (state.options.settings.discord_rpc.enabled) state.StartDiscord();
#endif
    std::string error;
    const bool started = state.tail.Start(
        state.options.log_folder,
        [&state, self = watch.get()](std::string_view line) {
            state.record.Tick();
            if (const std::optional<GameEvent> event = state.events.Read(line)) {
                self->On(*event);
                return;
            }
#ifdef NIGHTCAP_HAS_DISCORD_RPC
            if (state.discord == nullptr) return;
            if (const std::optional<GameStatus> status = ParseGameStatus(line)) state.discord->apply(*status);
#endif
        },
        &error);
    if (!started) std::fprintf(stderr, "nightcap: %s\n", error.c_str());
    return watch;
}

}
