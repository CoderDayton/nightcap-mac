// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/discord_presence.h"

#include <poll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>

#include <nlohmann/json.hpp>

#include "nightcap/session/server_history.h"

#include "nightcap/network/http_client.h"

namespace nightcap::session::discord {
namespace {

using Json = nlohmann::json;

constexpr std::size_t kTextMax = 128;
constexpr std::size_t kUrlMax = 512;
constexpr std::size_t kServerIdMax = 128;
constexpr std::size_t kAssetKeyMax = 32;
constexpr std::size_t kErrorMessageMax = 256;
constexpr std::size_t kFrameMax = std::size_t{1} << 20;
constexpr int kSocketTimeoutMs = 2000;
constexpr int kPollSliceMs = 500;
constexpr int kSendLimit = 5;
constexpr std::size_t kAssetCacheMax = 64;
constexpr auto kAssetRetry = std::chrono::seconds(60);

std::string cut_utf8(std::string text, std::size_t max) {
    if (text.size() <= max) return text;
    std::size_t end = max;
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) --end;
    text.resize(end);
    return text;
}

bool has_control(std::string_view text) {
    return std::any_of(text.begin(), text.end(), [](char c) {
        const auto b = static_cast<unsigned char>(c);
        return b < 0x20 || b == 0x7f;
    });
}

bool safe_image_url(std::string_view url) {
    return url.starts_with("https://") && url.size() <= kUrlMax && !has_control(url);
}

bool asset_key(std::string_view key) {
    if (key.empty() || key.size() > kAssetKeyMax) return false;
    return std::all_of(key.begin(), key.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
    });
}

struct Values {
    std::string_view name;
    std::string_view icon;
    std::string_view creator;
};

std::string render(std::string_view tmpl, const Values& values) {
    const std::array<std::pair<std::string_view, std::string_view>, 3> table{{
        {"{place_name}", values.name},
        {"{place_icon}", values.icon},
        {"{creator_name}", values.creator},
    }};
    std::string out;
    std::size_t i = 0;
    while (i < tmpl.size()) {
        bool matched = false;
        if (tmpl[i] == '{') {
            for (const auto& [token, value] : table) {
                if (!tmpl.substr(i).starts_with(token)) continue;
                if (value.empty()) return {};
                out += value;
                i += token.size();
                matched = true;
                break;
            }
        }
        if (!matched) out += tmpl[i++];
    }
    return out;
}

bool valid_target(const Launch& launch) {
    if (launch.place_id <= 0) return false;
    return launch.server_id.size() <= kServerIdMax && !has_control(launch.server_id);
}

std::string percent_encode(std::string_view text) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    for (const char c : text) {
        const auto b = static_cast<unsigned char>(c);
        const bool plain = (b >= 'a' && b <= 'z') || (b >= 'A' && b <= 'Z') || (b >= '0' && b <= '9') || b == '-' ||
                           b == '_' || b == '.' || b == '~';
        if (plain) {
            out += c;
        } else {
            out += '%';
            out += kHex[b >> 4];
            out += kHex[b & 0x0F];
        }
    }
    return out;
}

const char* phase_name(Phase phase) {
    switch (phase) {
    case Phase::kBrowsing: return "browsing";
    case Phase::kJoining: return "joining";
    case Phase::kPlaying: return "playing";
    }
    return "browsing";
}

std::string dump(const Json& json) { return json.dump(-1, ' ', false, Json::error_handler_t::replace); }

bool field_is(const Json& json, const char* key, std::string_view want) {
    if (!json.is_object()) return false;
    const auto it = json.find(key);
    return it != json.end() && it->is_string() && it->get<std::string>() == want;
}

const Json* field(const Json& json, const char* key) {
    if (!json.is_object()) return nullptr;
    const auto it = json.find(key);
    return it == json.end() ? nullptr : &*it;
}

const Json* first_datum(const Json& json) {
    const Json* data = field(json, "data");
    if (data == nullptr || !data->is_array() || data->empty()) return nullptr;
    return &(*data)[0];
}

std::string string_value(const Json* json) {
    return json != nullptr && json->is_string() ? json->get<std::string>() : std::string{};
}

std::optional<std::int64_t> positive_int64(const Json* json) {
    if (json == nullptr || !json->is_number_integer()) return std::nullopt;
    if (json->is_number_unsigned()) {
        const auto value = json->get<std::uint64_t>();
        if (value == 0 || value > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
            return std::nullopt;
        }
        return static_cast<std::int64_t>(value);
    }
    const auto value = json->get<std::int64_t>();
    if (value <= 0) return std::nullopt;
    return value;
}

std::optional<Json> get_json(network::HttpClient& http, const std::string& url, const std::atomic<bool>& cancel) {
    const network::HttpResult got = http.Get(url, &cancel);
    if (!got) return std::nullopt;
    Json json = Json::parse(got->body, nullptr, false);
    if (json.is_discarded()) return std::nullopt;
    return std::optional<Json>(std::in_place, std::move(json));
}

}

Place LookupPlace(network::HttpClient& http, std::int64_t place_id, const std::atomic<bool>& cancel) {
    Place place;
    try {
        const std::optional<Json> universe_json = get_json(
            http, "https://apis.roblox.com/universes/v1/places/" + std::to_string(place_id) + "/universe", cancel);
        if (!universe_json) return place;
        const std::optional<std::int64_t> universe = positive_int64(field(*universe_json, "universeId"));
        if (!universe || cancel.load()) return place;
        const std::string id = std::to_string(*universe);

        if (const std::optional<Json> games =
                get_json(http, "https://games.roblox.com/v1/games?universeIds=" + id, cancel)) {
            if (const Json* entry = first_datum(*games)) {
                place.name = cut_utf8(string_value(field(*entry, "name")), kTextMax);
                const Json* creator = field(*entry, "creator");
                if (creator != nullptr) place.creator = cut_utf8(string_value(field(*creator, "name")), kTextMax);
            }
        }
        if (cancel.load()) return place;

        if (const std::optional<Json> icons =
                get_json(http,
                         "https://thumbnails.roblox.com/v1/games/icons?universeIds=" + id +
                             "&returnPolicy=PlaceHolder&size=512x512&format=Png&isCircular=false",
                         cancel)) {
            if (const Json* entry = first_datum(*icons)) {
                std::string url = string_value(field(*entry, "imageUrl"));
                if (safe_image_url(url)) place.icon_url = std::move(url);
            }
        }
    } catch (...) {
    }
    return place;
}

std::string LookupAssetImage(network::HttpClient& http, std::int64_t asset_id, const std::atomic<bool>& cancel) {
    try {
        const std::optional<Json> thumbs =
            get_json(http,
                     "https://thumbnails.roblox.com/v1/assets?assetIds=" + std::to_string(asset_id) +
                         "&returnPolicy=PlaceHolder&size=512x512&format=Png&isCircular=false",
                     cancel);
        if (!thumbs) return {};
        const Json* entry = first_datum(*thumbs);
        if (entry == nullptr || !field_is(*entry, "state", "Completed")) return {};
        std::string url = string_value(field(*entry, "imageUrl"));
        return safe_image_url(url) ? url : std::string{};
    } catch (...) {
        return {};
    }
}

namespace {

PlaceLookup http_lookup(const network::HttpOptions& options) {
    auto http = std::make_shared<network::HttpClient>(options);
    return
        [http](std::int64_t place_id, const std::atomic<bool>& cancel) { return LookupPlace(*http, place_id, cancel); };
}

AssetLookup http_asset_lookup(const network::HttpOptions& options) {
    auto http = std::make_shared<network::HttpClient>(options);
    return [http](std::int64_t asset_id, const std::atomic<bool>& cancel) {
        return LookupAssetImage(*http, asset_id, cancel);
    };
}

std::vector<std::string> default_socket_dirs() {
    std::vector<std::string> out;
    const auto add = [&out](std::string dir) {
        if (dir.empty() || std::find(out.begin(), out.end(), dir) != out.end()) return;
        out.push_back(std::move(dir));
    };
    const char* runtime = std::getenv("XDG_RUNTIME_DIR");
    if (runtime != nullptr && *runtime != '\0') {
        const std::string base = runtime;
        add(base);
        add(base + "/app/com.discordapp.Discord");
        add(base + "/.flatpak/com.discordapp.Discord/xdg-run");
        add(base + "/snap.discord");
    }
    const char* tmp = std::getenv("TMPDIR");
    if (tmp != nullptr) add(tmp);
    add("/tmp");
    add("/run/user/" + std::to_string(::getuid()));
    return out;
}

std::string sanitize_message(const std::string& message) {
    std::string out = cut_utf8(message, kErrorMessageMax);
    for (char& c : out) {
        const auto b = static_cast<unsigned char>(c);
        if (b < 0x20 || b == 0x7f) c = ' ';
    }
    return out;
}

}

std::string join_url(const Launch& launch) {
    if (!valid_target(launch)) return {};
    // Roblox's own /games/start page drops gameInstanceId, so its Play button opens any server.
    std::string url = std::string(kJoinPage) + "#placeId=" + std::to_string(launch.place_id);
    if (!launch.server_id.empty()) url += "&gameInstanceId=" + percent_encode(launch.server_id);
    if (url.size() > kUrlMax) return {};
    return url;
}

bool is_public(const Launch& launch) { return valid_target(launch) && !launch.private_server; }

Activity build_activity(const config::DiscordRpcSettings& settings, Phase phase, const Launch* launch,
                        const Place& place, std::int64_t started_at) {
    const bool browsing = phase == Phase::kBrowsing;
    const bool joining_unnamed = phase == Phase::kJoining && place.name.empty();
    std::string place_name = place.name;
    if (!browsing && place_name.empty()) place_name = settings.text.unknown_place;
    const bool show = !browsing && !joining_unnamed && settings.show_place_name;

    Values values;
    if (show) {
        values.name = place_name;
        values.creator = place.creator;
        if (safe_image_url(place.icon_url)) values.icon = place.icon_url;
    }
    const auto text = [&values](const std::string& tmpl) { return cut_utf8(render(tmpl, values), kTextMax); };

    Activity activity;
    activity.name = text(settings.text.title);
    activity.state = text(settings.text.state);
    if (browsing) {
        activity.details = text(settings.text.browsing);
    } else if (joining_unnamed) {
        activity.details = text(settings.text.joining);
    } else if (settings.show_place_name) {
        activity.details = text(settings.text.playing);
    } else {
        activity.details = activity.state;
        activity.state.clear();
    }

    if (!browsing && !joining_unnamed) {
        if (phase == Phase::kPlaying && settings.show_elapsed_time && started_at > 0) {
            activity.start = started_at;
        }
        if (phase == Phase::kPlaying && settings.join_enabled && launch != nullptr &&
            (!settings.public_servers_only || is_public(*launch))) {
            activity.button_url = join_url(*launch);
            if (!activity.button_url.empty()) activity.button_label = settings.join_button_label;
        }
    }

    // Asset keys belong to the app that uploaded them; Roblox's has none.
    const bool keys = config::DiscordApplicationId(settings) != config::kRobloxDiscordApplicationId;
    const auto valid_image = [keys](std::string_view image) {
        return safe_image_url(image) || (keys && asset_key(image));
    };
    const std::string large = render(settings.images.large, values);
    if (!valid_image(large)) return activity;
    activity.large_image = large;
    activity.large_text = text(settings.images.large_text);
    const std::string small = render(settings.images.small, values);
    if (valid_image(small)) {
        activity.small_image = small;
        activity.small_text = text(settings.images.small_text);
    }
    return activity;
}

std::string activity_json(const Activity& activity) {
    Json json;
    json["type"] = 0;
    json["instance"] = true;
    if (!activity.details.empty()) json["details"] = activity.details;
    if (!activity.name.empty()) json["name"] = activity.name;
    if (!activity.state.empty()) json["state"] = activity.state;
    if (activity.start) json["timestamps"]["start"] = *activity.start;
    if (activity.end) json["timestamps"]["end"] = *activity.end;
    if (!activity.large_image.empty()) {
        Json& assets = json["assets"];
        assets["large_image"] = activity.large_image;
        if (!activity.large_text.empty()) assets["large_text"] = activity.large_text;
        if (!activity.small_image.empty()) {
            assets["small_image"] = activity.small_image;
            if (!activity.small_text.empty()) assets["small_text"] = activity.small_text;
        }
    }
    if (!activity.button_label.empty() && !activity.button_url.empty()) {
        Json button;
        button["label"] = activity.button_label;
        button["url"] = activity.button_url;
        json["buttons"] = Json::array();
        json["buttons"].push_back(std::move(button));
    }
    return dump(json);
}

Activity apply_game_status(Activity activity, const GameStatus& status, const AssetUrls& asset_urls) {
    const auto text = [](std::string& out, const StatusField<std::string>& field) {
        if (field.change == Change::kSet && !has_control(field.value)) out = cut_utf8(field.value, kTextMax);
        if (field.change == Change::kClear) out.clear();
    };
    const auto time = [](std::optional<std::int64_t>& out, const StatusField<std::int64_t>& field) {
        if (field.change == Change::kSet && field.value > 0) out = field.value;
        if (field.change == Change::kClear) out.reset();
    };
    const auto image = [&](std::string& url, std::string& hover, const StatusImage& game) {
        if (game.asset.change == Change::kClear) {
            url.clear();
            hover.clear();
            return;
        }
        if (game.asset.change == Change::kSet) {
            const auto found = asset_urls.find(game.asset.value);
            // The game's hover text belongs to its image; keep ours until that shows.
            if (found == asset_urls.end() || !safe_image_url(found->second)) return;
            url = found->second;
        }
        text(hover, game.text);
    };
    text(activity.details, status.details);
    text(activity.state, status.state);
    time(activity.start, status.start);
    time(activity.end, status.end);
    image(activity.large_image, activity.large_text, status.large);
    image(activity.small_image, activity.small_text, status.small);
    return activity;
}

struct Presence::Impl {
    using Clock = std::chrono::steady_clock;

    struct Desired {
        Phase phase = Phase::kBrowsing;
        std::optional<Launch> launch;
        std::int64_t started_at = 0;
        GameStatus status;
        // What the activity shows; Presence::update swaps it while the game runs.
        std::shared_ptr<const config::DiscordRpcSettings> settings;
        std::uint64_t seq = 1;
    };

    struct CacheEntry {
        Place place;
        int failures = 0;
        Clock::time_point next_try{};
        std::uint64_t version = 0;
    };

    struct Frame {
        std::uint32_t op = 0;
        std::string payload;
    };

    explicit Impl(PresenceOptions opts)
        : options(std::move(opts)),
          dirs(options.socket_dirs.empty() ? default_socket_dirs() : options.socket_dirs),
          lookup(options.lookup ? options.lookup : http_lookup(options.http)),
          asset_lookup(options.asset_lookup ? options.asset_lookup : http_asset_lookup(options.http)),
          wake_fd(::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK)) {
        desired.settings = std::make_shared<const config::DiscordRpcSettings>(options.settings);
    }

    ~Impl() {
        close_socket();
        if (wake_fd >= 0) ::close(wake_fd);
    }

    PresenceOptions options;
    std::vector<std::string> dirs;
    PlaceLookup lookup;
    AssetLookup asset_lookup;
    int wake_fd;
    std::atomic<bool> stop{false};
    std::atomic<bool> cancel{false};
    std::mutex mutex;
    Desired desired;
    std::thread worker;

    int fd = -1;
    std::uint64_t nonce = 0;
    std::deque<Clock::time_point> sends;
    std::map<std::int64_t, CacheEntry> cache;
    AssetUrls asset_urls;
    std::map<std::int64_t, Clock::time_point> asset_retry;
    std::uint64_t asset_version = 0;
    std::uint64_t sent_seq = 0;
    std::uint64_t sent_entry_version = 0;
    std::uint64_t sent_asset_version = 0;
    std::uint64_t fail_seq = 0;
    Clock::time_point next_connect{};

    void wake() {
        const std::uint64_t one = 1;
        ssize_t ignored = ::write(wake_fd, &one, sizeof(one));
        (void)ignored;
    }

    void drain_wake() {
        std::uint64_t value = 0;
        ssize_t ignored = ::read(wake_fd, &value, sizeof(value));
        (void)ignored;
    }

    void shutdown() {
        stop = true;
        cancel = true;
        wake();
        if (worker.joinable()) worker.join();
    }

    Desired snapshot() {
        const std::lock_guard<std::mutex> lock(mutex);
        return desired;
    }

    void close_socket() {
        if (fd >= 0) ::close(fd);
        fd = -1;
    }

    void drop() {
        close_socket();
        next_connect = Clock::now() + std::chrono::seconds(5);
        fail_seq = snapshot().seq;
    }

    bool open_socket() {
        for (const std::string& dir : dirs) {
            for (int i = 0; i < 10; ++i) {
                const std::string path = dir + "/discord-ipc-" + std::to_string(i);
                sockaddr_un addr{};
                if (path.size() >= sizeof(addr.sun_path)) continue;
                const int s = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
                if (s < 0) continue;
                timeval timeout{};
                timeout.tv_sec = kSocketTimeoutMs / 1000;
                ::setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
                ::setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
                addr.sun_family = AF_UNIX;
                std::memcpy(addr.sun_path, path.c_str(), path.size() + 1);
                if (::connect(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == 0) {
                    fd = s;
                    return true;
                }
                ::close(s);
            }
        }
        return false;
    }

    bool send_frame(std::uint32_t op, const std::string& payload) {
        if (fd < 0) return false;
        if (payload.size() > kFrameMax) {
            drop();
            return false;
        }
        std::string wire(8, '\0');
        const auto length = static_cast<std::uint32_t>(payload.size());
        for (std::size_t i = 0; i < 4; ++i) {
            wire[i] = static_cast<char>((op >> (8 * i)) & 0xFF);
            wire[4 + i] = static_cast<char>((length >> (8 * i)) & 0xFF);
        }
        wire += payload;
        std::size_t sent = 0;
        while (sent < wire.size()) {
            const ssize_t n = ::send(fd, wire.data() + sent, wire.size() - sent, MSG_NOSIGNAL);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) {
                drop();
                return false;
            }
            sent += static_cast<std::size_t>(n);
        }
        return true;
    }

    bool read_exact(void* out, std::size_t length) {
        auto* bytes = static_cast<char*>(out);
        std::size_t got = 0;
        while (got < length) {
            const ssize_t n = ::recv(fd, bytes + got, length - got, 0);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return false;
            got += static_cast<std::size_t>(n);
        }
        return true;
    }

    std::optional<Frame> read_frame() {
        if (fd < 0) return std::nullopt;
        std::array<unsigned char, 8> header{};
        if (!read_exact(header.data(), header.size())) {
            drop();
            return std::nullopt;
        }
        Frame frame;
        std::uint32_t length = 0;
        for (std::size_t i = 0; i < 4; ++i) {
            frame.op |= static_cast<std::uint32_t>(header[i]) << (8 * i);
            length |= static_cast<std::uint32_t>(header[4 + i]) << (8 * i);
        }
        if (length > kFrameMax) {
            drop();
            return std::nullopt;
        }
        frame.payload.resize(length);
        if (length != 0 && !read_exact(frame.payload.data(), length)) {
            drop();
            return std::nullopt;
        }
        return frame;
    }

    bool wait_readable(int timeout_ms) {
        const auto deadline = Clock::now() + std::chrono::milliseconds(timeout_ms);
        while (!stop.load()) {
            const auto left = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now()).count();
            if (left <= 0) return false;
            pollfd fds[2] = {{fd, POLLIN, 0}, {wake_fd, POLLIN, 0}};
            const int r = ::poll(fds, 2, static_cast<int>(left));
            if (r < 0 && errno != EINTR) return false;
            if (r <= 0) continue;
            if ((fds[1].revents & POLLIN) != 0) drain_wake();
            if ((fds[0].revents & (POLLIN | POLLHUP | POLLERR)) != 0) return true;
        }
        return false;
    }

    bool connect_and_handshake() {
        if (!open_socket()) return false;
        Json hello;
        hello["v"] = 1;
        hello["client_id"] = config::DiscordApplicationId(options.settings);
        if (!send_frame(0, dump(hello))) return false;
        for (int i = 0; i < 3; ++i) {
            if (!wait_readable(kSocketTimeoutMs)) return false;
            const std::optional<Frame> frame = read_frame();
            if (!frame) return false;
            if (frame->op == 3) {
                if (!send_frame(4, frame->payload)) return false;
                continue;
            }
            if (frame->op != 1) return false;
            return field_is(Json::parse(frame->payload, nullptr, false), "evt", "READY");
        }
        return false;
    }

    void handle_incoming() {
        const std::optional<Frame> frame = read_frame();
        if (!frame) return;
        switch (frame->op) {
        case 2: drop(); break;
        case 3: send_frame(4, frame->payload); break;
        case 1: {
            const Json json = Json::parse(frame->payload, nullptr, false);
            if (!field_is(json, "evt", "ERROR")) break;
            const Json* data = field(json, "data");
            std::string code = "?";
            std::string message;
            if (data != nullptr) {
                const Json* c = field(*data, "code");
                if (c != nullptr && c->is_number_integer()) code = c->dump();
                message = sanitize_message(string_value(field(*data, "message")));
            }
            std::fprintf(stderr, "  [discord-rpc] request rejected code=%s: %s\n", code.c_str(), message.c_str());
            break;
        }
        default: break;
        }
    }

    bool wait_slice(int timeout_ms) {
        const bool connected = fd >= 0;
        pollfd fds[2] = {{wake_fd, POLLIN, 0}, {fd, POLLIN, 0}};
        const int r = ::poll(fds, connected ? 2 : 1, timeout_ms);
        if (r <= 0) return false;
        bool changed = false;
        if ((fds[0].revents & POLLIN) != 0) {
            drain_wake();
            changed = true;
        }
        if (connected) {
            if ((fds[1].revents & POLLIN) != 0) {
                handle_incoming();
            } else if ((fds[1].revents & (POLLHUP | POLLERR | POLLNVAL)) != 0) {
                drop();
            }
            if (fd < 0) changed = true;
        }
        return changed;
    }

    void idle(Clock::time_point deadline) {
        while (!stop.load()) {
            const auto left = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now()).count();
            if (left <= 0) return;
            if (wait_slice(static_cast<int>(std::min<std::int64_t>(left, kPollSliceMs)))) return;
        }
    }

    bool send_activity(const Json& activity) {
        Json command;
        command["cmd"] = "SET_ACTIVITY";
        command["args"]["pid"] = static_cast<std::int64_t>(::getpid());
        command["args"]["activity"] = activity;
        command["nonce"] = std::to_string(++nonce);
        return send_frame(1, dump(command));
    }

    void farewell() {
        if (fd < 0) return;
        send_activity(Json(nullptr));
        close_socket();
    }

    void do_lookup(std::int64_t place_id, CacheEntry& entry) {
        Place got;
        try {
            got = lookup(place_id, cancel);
        } catch (...) {
        }
        if (stop.load()) return;
        bool changed = false;
        const auto merge = [&changed](std::string& have, const std::string& value) {
            if (value.empty() || value == have) return;
            have = value;
            changed = true;
        };
        merge(entry.place.name, got.name);
        merge(entry.place.creator, got.creator);
        merge(entry.place.icon_url, got.icon_url);
        if (changed) ++entry.version;
        const auto now = Clock::now();
        if (!entry.place.name.empty() && !entry.place.icon_url.empty()) {
            entry.failures = 0;
            entry.next_try = now;
            return;
        }
        const long delay = std::min(300L, 10L << std::min(entry.failures, 5));
        ++entry.failures;
        entry.next_try = now + std::chrono::seconds(delay);
        std::fprintf(stderr, "  [discord-rpc] place details incomplete; retry in %lds place_id=%lld\n", delay,
                     static_cast<long long>(place_id));
    }

    bool shows_status(const Desired& d) const {
        return d.phase == Phase::kPlaying && d.settings->game_status && d.settings->show_place_name;
    }

    // An asset not looked up yet, or one whose failed lookup is due again.
    std::optional<std::int64_t> pending_asset(const GameStatus& status, Clock::time_point now) const {
        for (const StatusImage* image : {&status.large, &status.small}) {
            if (image->asset.change != Change::kSet) continue;
            const auto retry = asset_retry.find(image->asset.value);
            if (!asset_urls.contains(image->asset.value) || (retry != asset_retry.end() && now >= retry->second)) {
                return image->asset.value;
            }
        }
        return std::nullopt;
    }

    std::optional<Clock::time_point> next_asset_retry(const GameStatus& status) const {
        std::optional<Clock::time_point> next;
        for (const StatusImage* image : {&status.large, &status.small}) {
            if (image->asset.change != Change::kSet) continue;
            const auto retry = asset_retry.find(image->asset.value);
            if (retry != asset_retry.end() && (!next || retry->second < *next)) next = retry->second;
        }
        return next;
    }

    void look_up_asset(std::int64_t asset_id, const GameStatus& status) {
        std::string url;
        try {
            url = asset_lookup(asset_id, cancel);
        } catch (...) {
        }
        if (stop.load()) return;
        if (!asset_urls.contains(asset_id) && asset_urls.size() >= kAssetCacheMax) {
            // Full: keep only what the game shows now.
            const auto unused = [&status](std::int64_t id) {
                return id != status.large.asset.value && id != status.small.asset.value;
            };
            std::erase_if(asset_urls, [&unused](const auto& e) { return unused(e.first); });
            std::erase_if(asset_retry, [&unused](const auto& e) { return unused(e.first); });
        }
        if (!safe_image_url(url)) url.clear();
        if (url.empty()) {
            asset_retry[asset_id] = Clock::now() + kAssetRetry;
        } else {
            asset_retry.erase(asset_id);
        }
        const auto [it, added] = asset_urls.try_emplace(asset_id);
        if (!added && it->second == url) return;
        it->second = std::move(url);
        ++asset_version;
    }

    bool rate_limited(Clock::time_point& until) {
        const auto now = Clock::now();
        while (!sends.empty() && now - sends.front() >= std::chrono::seconds(20)) sends.pop_front();
        if (sends.size() < static_cast<std::size_t>(kSendLimit)) return false;
        until = sends.front() + std::chrono::seconds(20);
        return true;
    }

    void publish(const Desired& d, const Place& place, std::uint64_t entry_version) {
        Activity activity = build_activity(*d.settings, d.phase, d.launch ? &*d.launch : nullptr, place, d.started_at);
        if (shows_status(d)) activity = apply_game_status(std::move(activity), d.status, asset_urls);
        sends.push_back(Clock::now());
        if (!send_activity(Json::parse(activity_json(activity)))) return;
        sent_seq = d.seq;
        sent_entry_version = entry_version;
        sent_asset_version = asset_version;
        std::fprintf(stderr, "  [discord-rpc] sent phase=%s\n", phase_name(d.phase));
    }

    void run() {
        while (!stop.load()) {
            if (fd < 0) {
                if (Clock::now() < next_connect && snapshot().seq == fail_seq) {
                    idle(next_connect);
                    continue;
                }
                if (!connect_and_handshake()) {
                    drop();
                    continue;
                }
                std::fprintf(stderr, "  [discord-rpc] connected to Discord\n");
                sent_seq = 0;
                continue;
            }

            const Desired d = snapshot();
            const bool wants_place = d.phase != Phase::kBrowsing && d.launch && d.launch->place_id > 0;
            CacheEntry* entry = wants_place ? &cache[d.launch->place_id] : nullptr;
            const auto now = Clock::now();
            const bool missing = entry != nullptr && (entry->place.name.empty() || entry->place.icon_url.empty());
            const bool due = missing && now >= entry->next_try;

            if (due && entry->place.name.empty()) {
                do_lookup(d.launch->place_id, *entry);
                continue;
            }
            const bool status = shows_status(d);
            if (status) {
                if (const std::optional<std::int64_t> asset = pending_asset(d.status, now)) {
                    look_up_asset(*asset, d.status);
                    continue;
                }
            }
            const bool dirty = d.seq != sent_seq || (entry != nullptr && entry->version != sent_entry_version) ||
                               (status && asset_version != sent_asset_version);
            if (dirty) {
                Clock::time_point until;
                if (rate_limited(until)) {
                    idle(until);
                    continue;
                }
                publish(d, entry != nullptr ? entry->place : Place{}, entry != nullptr ? entry->version : 0);
                continue;
            }
            if (due) {
                do_lookup(d.launch->place_id, *entry);
                continue;
            }
            Clock::time_point wake_at = missing ? entry->next_try : now + std::chrono::hours(1);
            if (status) {
                if (const std::optional<Clock::time_point> retry = next_asset_retry(d.status))
                    wake_at = std::min(wake_at, *retry);
            }
            idle(wake_at);
        }
        farewell();
    }
};

Presence::Presence(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

Presence::~Presence() {
    if (impl_) impl_->shutdown();
}

Result<std::unique_ptr<Presence>> Presence::start(PresenceOptions options) {
    if (config::DiscordApplicationId(options.settings).empty()) return fail("no Discord application ID is bundled");
    if (!options.settings.enabled) return fail("Discord presence is disabled");
    auto impl = std::make_unique<Impl>(std::move(options));
    if (impl->wake_fd < 0) return fail(std::string("cannot create wake descriptor: ") + std::strerror(errno));
    try {
        Impl* raw = impl.get();
        impl->worker = std::thread([raw] { raw->run(); });
    } catch (const std::system_error& error) {
        return fail(std::string("cannot start Discord thread: ") + error.what());
    }
    return std::unique_ptr<Presence>(new Presence(std::move(impl)));
}

void Presence::set(Phase phase, const Launch* launch) {
    const std::int64_t started_at = phase == Phase::kPlaying ? static_cast<std::int64_t>(std::time(nullptr)) : 0;
    {
        const std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->desired.phase = phase;
        if (launch != nullptr) {
            impl_->desired.launch = *launch;
        } else {
            impl_->desired.launch.reset();
        }
        impl_->desired.started_at = started_at;
        if (phase != Phase::kPlaying) impl_->desired.status = {};
        ++impl_->desired.seq;
    }
    std::fprintf(stderr, "  [discord-rpc] queued phase=%s place_id=%lld\n", phase_name(phase),
                 static_cast<long long>(launch != nullptr ? launch->place_id : 0));
    impl_->wake();
}

void Presence::apply(const GameStatus& status) {
    {
        const std::lock_guard<std::mutex> lock(impl_->mutex);
        const config::DiscordRpcSettings& settings = *impl_->desired.settings;
        if (!settings.game_status || !settings.show_place_name) return;
        if (impl_->desired.phase == Phase::kBrowsing) return;
        if (!Merge(impl_->desired.status, status) || impl_->desired.phase != Phase::kPlaying) return;
        ++impl_->desired.seq;
    }
    std::fprintf(stderr, "  [discord-rpc] queued game status\n");
    impl_->wake();
}

void Presence::update(config::DiscordRpcSettings settings) {
    {
        const std::lock_guard<std::mutex> lock(impl_->mutex);
        const config::DiscordRpcSettings& current = *impl_->desired.settings;
        // The connection was made for this app; another one, or turning presence off, waits for the next start.
        settings.enabled = current.enabled;
        settings.app = current.app;
        settings.application_id = current.application_id;
        if (config::SameDiscordDisplay(settings, current)) return;
        impl_->desired.settings = std::make_shared<const config::DiscordRpcSettings>(std::move(settings));
        ++impl_->desired.seq;
    }
    std::fprintf(stderr, "  [discord-rpc] queued new settings\n");
    impl_->wake();
}

}
