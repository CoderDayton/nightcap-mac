// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/config/settings.h"
#include "nightcap/network/http_client.h"
#include "nightcap/session/game_status.h"

namespace nightcap::session::discord {

enum class Phase { kBrowsing, kJoining, kPlaying };

struct Launch {
    std::int64_t place_id = 0;
    std::string server_id;
    bool private_server = false;
};

struct Place {
    std::string name;
    std::string creator;
    std::string icon_url;
};

struct Activity {
    std::string name, details, state;
    std::optional<std::int64_t> start, end;
    std::string large_image, large_text, small_image, small_text;
    std::string button_label, button_url;
};

std::string join_url(const Launch& launch);
bool is_public(const Launch& launch);
Activity build_activity(const config::DiscordRpcSettings& settings, Phase phase, const Launch* launch,
                        const Place& place, std::int64_t started_at);
std::string activity_json(const Activity& activity);

// Lays what a game set over `activity`. An image the game named shows once its
// URL is in `asset_urls`; until then, or if the lookup failed (""), ours stays.
using AssetUrls = std::map<std::int64_t, std::string>;
Activity apply_game_status(Activity activity, const GameStatus& status, const AssetUrls& asset_urls);

using PlaceLookup = std::function<Place(std::int64_t place_id, const std::atomic<bool>& cancel)>;
// An https image URL for a Roblox asset, or "".
using AssetLookup = std::function<std::string(std::int64_t asset_id, const std::atomic<bool>& cancel)>;

// Name, creator and icon from Roblox's public games API; fields it can't get stay empty.
Place LookupPlace(network::HttpClient& http, std::int64_t place_id, const std::atomic<bool>& cancel);
std::string LookupAssetImage(network::HttpClient& http, std::int64_t asset_id, const std::atomic<bool>& cancel);

struct PresenceOptions {
    config::DiscordRpcSettings settings;
    std::vector<std::string> socket_dirs;
    PlaceLookup lookup;
    AssetLookup asset_lookup;
    network::HttpOptions http;
};

class Presence {
public:
    static Result<std::unique_ptr<Presence>> start(PresenceOptions options);
    ~Presence();
    Presence(const Presence&) = delete;
    Presence& operator=(const Presence&) = delete;

    void set(Phase phase, const Launch* launch);
    // Held until the next join or leave; shown only while playing.
    void apply(const GameStatus& status);
    // Shows new text, images and join settings on the open connection. The app and
    // the on/off switch keep their start values.
    void update(config::DiscordRpcSettings settings);

private:
    struct Impl;
    explicit Presence(std::unique_ptr<Impl> impl);

    std::unique_ptr<Impl> impl_;
};

}
