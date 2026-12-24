// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/server_history.h"

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cerrno>

#include "nightcap/runtime/text_file.h"

namespace nightcap::session {
namespace {

namespace fs = std::filesystem;
using json = nlohmann::json;

// 100 servers of about 300 bytes each; anything far larger isn't ours.
constexpr std::size_t kReadLimit = 1 << 20;
constexpr std::size_t kJobIdMax = 64;
constexpr std::size_t kTextMax = 512;

// Codes go into a link unescaped, as the client log parser kept them.
bool LinkSafe(std::string_view code) {
    return code.size() <= 128 &&
           std::ranges::all_of(code, [](unsigned char c) { return std::isalnum(c) != 0 || c == '-' || c == '_'; });
}

bool Reserved(const PastServer& server) {
    return server.join_type == "reserved" || server.join_type == "teleport-reserved";
}

bool ValidJobId(std::string_view id) {
    return id.size() <= kJobIdMax &&
           std::ranges::all_of(id, [](unsigned char c) { return std::isxdigit(c) != 0 || c == '-'; });
}

std::string Text(const json& entry, const char* key) {
    const auto found = entry.find(key);
    if (found == entry.end() || !found->is_string()) return {};
    std::string value = found->get<std::string>();
    return value.size() <= kTextMax ? value : std::string();
}

json ToJson(const PastServer& server) {
    json entry = {
        {"place_id", server.place_id},
        {"job_id", server.job_id},
        {"public", server.public_server},
        {"last_played", server.last_played}};
    if (!server.place_name.empty()) entry["name"] = server.place_name;
    if (!server.icon_url.empty()) entry["icon"] = server.icon_url;
    if (!server.region.empty()) entry["region"] = server.region;
    if (!server.join_type.empty()) entry["join"] = server.join_type;
    if (!server.access_code.empty()) entry["access_code"] = server.access_code;
    if (!server.link_code.empty()) entry["link_code"] = server.link_code;
    return entry;
}

bool SameServer(const PastServer& a, const PastServer& b) { return a.place_id == b.place_id && a.job_id == b.job_id; }

class FileLock {
public:
    explicit FileLock(const fs::path& file) {
        const std::string lock = file.native() + ".lock";
        fd_ = ::open(lock.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (fd_ < 0) return;
        while (::flock(fd_, LOCK_EX) != 0) {
            if (errno == EINTR) continue;
            ::close(fd_);
            fd_ = -1;
            return;
        }
    }
    ~FileLock() {
        if (fd_ >= 0) ::close(fd_);
    }
    FileLock(const FileLock&) = delete;
    FileLock& operator=(const FileLock&) = delete;
    explicit operator bool() const { return fd_ >= 0; }

private:
    int fd_ = -1;
};

// Writers rebuild the file from what they read, so one they cannot read is left alone and
// one that doesn't parse is kept beside it rather than replaced by an empty list.
Result<void> ReadyToRewrite(const fs::path& file, const char* key) {
    const runtime::TextRead read = runtime::ReadTextFile(file, true, kReadLimit);
    if (!read) return fail(read.error);
    if (read.missing) return {};
    const json document = json::parse(read.text, nullptr, false);
    if (document.is_object() && document.contains(key) && document[key].is_array()) return {};
    std::error_code error;
    fs::rename(file, file.string() + ".bad", error);
    if (error) return fail("set aside " + file.string() + ": " + error.message());
    return {};
}

}

fs::path ServerHistoryFile(const fs::path& state_root) { return state_root / "servers.json"; }

ServerList ReadServerHistory(const fs::path& file) {
    const runtime::TextRead read = runtime::ReadTextFile(file, true, kReadLimit);
    if (!read || read.missing) return {};
    const json document = json::parse(read.text, nullptr, false);
    if (!document.is_object() || !document.contains("servers") || !document["servers"].is_array()) return {};
    ServerList list;
    for (const json& entry : document["servers"]) {
        if (!entry.is_object()) continue;
        const auto place = entry.find("place_id");
        if (place == entry.end() || !place->is_number_integer() || place->get<std::int64_t>() <= 0) continue;
        PastServer server;
        server.place_id = place->get<std::int64_t>();
        server.job_id = Text(entry, "job_id");
        if (!ValidJobId(server.job_id)) continue;
        const auto is_public = entry.find("public");
        server.public_server = is_public != entry.end() && is_public->is_boolean() && is_public->get<bool>();
        const auto played = entry.find("last_played");
        if (played != entry.end() && played->is_number_integer()) server.last_played = played->get<std::int64_t>();
        server.place_name = Text(entry, "name");
        server.icon_url = Text(entry, "icon");
        server.region = Text(entry, "region");
        server.join_type = Text(entry, "join");
        server.access_code = Text(entry, "access_code");
        server.link_code = Text(entry, "link_code");
        if (!LinkSafe(server.access_code)) server.access_code.clear();
        if (!LinkSafe(server.link_code)) server.link_code.clear();
        if (std::ranges::none_of(list, [&](const PastServer& seen) { return SameServer(seen, server); })) {
            list.push_back(std::move(server));
        }
    }
    return list;
}

void AddServer(ServerList& list, PastServer server, std::size_t keep) {
    const auto old = std::ranges::find_if(list, [&](const PastServer& seen) { return SameServer(seen, server); });
    if (old != list.end()) {
        if (server.place_name.empty()) server.place_name = old->place_name;
        if (server.icon_url.empty()) server.icon_url = old->icon_url;
        if (server.region.empty()) server.region = old->region;
        list.erase(old);
    }
    // A later visit to the place by another server still has its name.
    if (server.place_name.empty() || server.icon_url.empty()) {
        for (const PastServer& seen : list) {
            if (seen.place_id != server.place_id) continue;
            if (server.place_name.empty()) server.place_name = seen.place_name;
            if (server.icon_url.empty()) server.icon_url = seen.icon_url;
            break;
        }
    }
    list.insert(list.begin(), std::move(server));
    if (list.size() > keep) list.resize(keep);
}

Result<void> UpdateServerHistory(const fs::path& file, const std::function<void(ServerList&)>& change) {
    if (const Result<void> folder =
            runtime::EnsurePrivateDirectory(file.parent_path(), runtime::ExistingDirectory::kKeepMode);
        !folder) {
        return folder;
    }
    const FileLock lock(file);
    if (!lock) return fail(runtime::ErrnoMessage("lock " + file.string(), errno));
    NIGHTCAP_TRY_VOID(ReadyToRewrite(file, "servers"));
    ServerList list = ReadServerHistory(file);
    const ServerList before = list;
    change(list);
    std::error_code missing;
    if (list == before && fs::exists(file, missing)) return {};
    json servers = json::array();
    for (const PastServer& server : list) servers.push_back(ToJson(server));
    return runtime::AtomicWritePrivate(file, json{{"servers", servers}}.dump(1) + "\n");
}

std::string RejoinLink(const PastServer& server) {
    std::string link = "roblox://experiences/start?placeId=" + std::to_string(server.place_id);
    if (!server.link_code.empty()) {
        link += "&linkCode=" + server.link_code;
    } else if (!server.access_code.empty()) {
        link += (Reserved(server) ? "&reservedServerAccessCode=" : "&accessCode=") + server.access_code;
    } else if (server.public_server && !server.job_id.empty()) {
        link += "&gameInstanceId=" + server.job_id;
    }
    return link;
}

namespace {

std::int64_t PlaceNumber(std::string_view text) {
    std::int64_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc() && end == text.data() + text.size() && value > 0 ? value : 0;
}

// Query parameters by name, case-insensitively, as the client's own link pattern reads them.
std::optional<std::string_view> Parameter(std::string_view query, std::string_view name) {
    while (!query.empty()) {
        const std::size_t amp = query.find('&');
        const std::string_view pair = query.substr(0, amp);
        const std::size_t eq = pair.find('=');
        const std::string_view key = pair.substr(0, eq);
        if (eq != std::string_view::npos && key.size() == name.size() &&
            std::ranges::equal(key, name, [](char a, char b) {
                return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
            })) {
            return pair.substr(eq + 1);
        }
        if (amp == std::string_view::npos) break;
        query.remove_prefix(amp + 1);
    }
    return std::nullopt;
}

std::string_view Trim(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())) != 0) text.remove_prefix(1);
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())) != 0) text.remove_suffix(1);
    return text;
}

bool StripPrefix(std::string_view& text, std::string_view prefix) {
    if (!text.starts_with(prefix)) return false;
    text.remove_prefix(prefix.size());
    return true;
}

}

std::optional<std::string> JoinLink(std::string_view typed) {
    std::string_view text = Trim(typed);
    const bool join_page = StripPrefix(text, kJoinPage) && StripPrefix(text, "#");
    // A web page's #!/about or #!/game-instances is not part of the game's link.
    text = text.substr(0, text.find('#'));
    if (const std::int64_t place = PlaceNumber(text)) return RejoinLink({.place_id = place});
    PastServer server{.public_server = true};
    std::string_view query;
    if (join_page) {
        query = text;
    } else if (StripPrefix(text, "roblox://")) {
        StripPrefix(text, "experiences/start?");
        query = text;
    } else {
        StripPrefix(text, "https://") || StripPrefix(text, "http://");
        StripPrefix(text, "www.");
        if (!StripPrefix(text, "roblox.com/")) return std::nullopt;
        // A language folder such as de/ or pt-br/ comes before games/.
        if (const std::size_t slash = text.find('/');
            slash != std::string_view::npos && slash <= 5 && !text.starts_with("games/")) {
            text.remove_prefix(slash + 1);
        }
        if (!StripPrefix(text, "games/")) return std::nullopt;
        const std::size_t mark = text.find('?');
        const std::string_view path = text.substr(0, mark);
        query = mark == std::string_view::npos ? std::string_view() : text.substr(mark + 1);
        if (path != "start") server.place_id = PlaceNumber(path.substr(0, path.find('/')));
    }
    if (server.place_id == 0) server.place_id = PlaceNumber(Parameter(query, "placeId").value_or(""));
    if (server.place_id == 0) return std::nullopt;
    const std::string_view job = Parameter(query, "gameInstanceId").value_or("");
    std::string_view code = Parameter(query, "privateServerLinkCode").value_or("");
    if (code.empty()) code = Parameter(query, "linkCode").value_or("");
    if (!ValidJobId(job) || !LinkSafe(code)) return std::nullopt;
    server.job_id = std::string(job);
    server.link_code = std::string(code);
    return RejoinLink(server);
}

std::optional<std::string> ServerShareCode(std::string_view typed) {
    std::string_view text = Trim(typed);
    text = text.substr(0, text.find('#'));
    StripPrefix(text, "https://") || StripPrefix(text, "http://");
    StripPrefix(text, "www.");
    if (!StripPrefix(text, "roblox.com/share")) return std::nullopt;
    StripPrefix(text, "/");
    if (!StripPrefix(text, "?")) return std::nullopt;
    const std::string_view type = Parameter(text, "type").value_or("");
    const std::string_view code = Parameter(text, "code").value_or("");
    const bool server = std::ranges::equal(type, std::string_view("server"), [](char a, char b) {
        return std::tolower(static_cast<unsigned char>(a)) == b;
    });
    if (!server || code.empty() || !LinkSafe(code)) return std::nullopt;
    return std::string(code);
}

Result<std::string> ResolveServerShare(std::string_view code, const PostSignedIn& post, const FetchText& fetch,
                                       const std::atomic<bool>& cancel) {
    const std::string url = "https://apis.roblox.com/sharelinks/v1/resolve-link";
    const std::string body = json{{"linkId", std::string(code)}, {"linkType", "Server"}}.dump();
    NIGHTCAP_TRY(reply, post(url, body, "", cancel));
    if (reply.status == 403 && !reply.csrf_token.empty()) {
        NIGHTCAP_TRY(again, post(url, body, reply.csrf_token, cancel));
        reply = std::move(again);
    }
    if (reply.status == 401) return fail("Sign in to Roblox in Nightcap to join from a share link");
    if (reply.status != 200)
        return fail("Roblox didn't open the share link (HTTP " + std::to_string(reply.status) + ")");

    const json answer = json::parse(reply.body, nullptr, false);
    const json invite = answer.is_object() ? answer.value("privateServerInviteData", json()) : json();
    if (!invite.is_object()) return fail("Roblox's answer for the share link wasn't understood");
    const std::string status = invite.value("status", "");
    if (status != "Valid" && status != "Expired") return fail("That private server link is no longer valid");
    const json universe = invite.value("universeId", json());
    const std::string link_code = invite.value("linkCode", "");
    if (!universe.is_number_integer() || universe.get<std::int64_t>() <= 0 || link_code.empty() ||
        !LinkSafe(link_code)) {
        return fail("Roblox's answer for the share link wasn't understood");
    }

    NIGHTCAP_TRY(
        games,
        fetch("https://games.roblox.com/v1/games?universeIds=" + std::to_string(universe.get<std::int64_t>()), cancel));
    const json found = json::parse(games, nullptr, false);
    const json listed = found.is_object() ? found.value("data", json()) : json();
    const json place =
        listed.is_array() && !listed.empty() && listed[0].is_object() ? listed[0].value("rootPlaceId", json()) : json();
    if (!place.is_number_integer() || place.get<std::int64_t>() <= 0) {
        return fail("Roblox didn't say which game the private server is in");
    }
    return RejoinLink({.place_id = place.get<std::int64_t>(), .link_code = link_code});
}

bool CanRejoin(const PastServer& server) {
    return !server.link_code.empty() || !server.access_code.empty() || (server.public_server && !server.job_id.empty());
}

std::string InviteLink(const PastServer& server) {
    if (server.place_id <= 0 || Reserved(server)) return {};
    const std::string place = std::to_string(server.place_id);
    if (!server.link_code.empty()) {
        return "https://www.roblox.com/games/" + place + "?privateServerLinkCode=" + server.link_code;
    }
    if (!server.public_server || !server.access_code.empty() || server.job_id.empty()) return {};
    return std::string(kJoinPage) + "#placeId=" + place + "&gameInstanceId=" + server.job_id;
}

fs::path PlayTimeFile(const fs::path& state_root) { return state_root / "play_time.json"; }

PlayTimes ReadPlayTime(const fs::path& file) {
    const runtime::TextRead read = runtime::ReadTextFile(file, true, kReadLimit);
    if (!read || read.missing) return {};
    const json document = json::parse(read.text, nullptr, false);
    if (!document.is_object() || !document.contains("places") || !document["places"].is_array()) return {};
    PlayTimes times;
    for (const json& entry : document["places"]) {
        if (!entry.is_object()) continue;
        const auto place = entry.find("place_id");
        const auto seconds = entry.find("seconds");
        if (place == entry.end() || !place->is_number_integer() || place->get<std::int64_t>() <= 0) continue;
        if (seconds == entry.end() || !seconds->is_number_integer() || seconds->get<std::int64_t>() < 0) continue;
        PlayTime& time = times[place->get<std::int64_t>()];
        time.seconds = seconds->get<std::int64_t>();
        if (const auto last = entry.find("last_played"); last != entry.end() && last->is_number_integer()) {
            time.last_played = last->get<std::int64_t>();
        }
    }
    return times;
}

namespace {

Result<void> WritePlayTime(const fs::path& file, const PlayTimes& times) {
    json places = json::array();
    for (const auto& [place, time] : times) {
        places.push_back({{"place_id", place}, {"seconds", time.seconds}, {"last_played", time.last_played}});
    }
    return runtime::AtomicWritePrivate(file, json{{"places", places}}.dump(1) + "\n");
}

}

Result<void> AddPlayTime(const fs::path& file, std::int64_t place_id, std::int64_t seconds, std::int64_t now) {
    if (place_id <= 0 || seconds <= 0) return {};
    if (const Result<void> folder =
            runtime::EnsurePrivateDirectory(file.parent_path(), runtime::ExistingDirectory::kKeepMode);
        !folder) {
        return folder;
    }
    const FileLock lock(file);
    if (!lock) return fail(runtime::ErrnoMessage("lock " + file.string(), errno));
    NIGHTCAP_TRY_VOID(ReadyToRewrite(file, "places"));
    PlayTimes times = ReadPlayTime(file);
    PlayTime& time = times[place_id];
    time.seconds += seconds;
    time.last_played = std::max(time.last_played, now);
    while (times.size() > kPlayTimeKeep) {
        times.erase(std::ranges::min_element(times, {}, [](const auto& entry) { return entry.second.last_played; }));
    }
    return WritePlayTime(file, times);
}

std::optional<PlayClock::Lap> PlayClock::Take(Clock::time_point now) {
    if (!running() || now <= since_) return std::nullopt;
    const auto whole = std::chrono::duration_cast<std::chrono::seconds>(now - since_);
    since_ += whole;
    if (whole.count() <= 0) return std::nullopt;
    return Lap{.place_id = place_, .seconds = whole.count()};
}

std::optional<PlayClock::Lap> PlayClock::Start(std::int64_t place_id, Clock::time_point now) {
    std::optional<Lap> ended = Stop(now);
    if (place_id > 0) {
        place_ = place_id;
        since_ = now;
    }
    return ended;
}

std::optional<PlayClock::Lap> PlayClock::Stop(Clock::time_point now) {
    std::optional<Lap> lap = Take(now);
    place_ = 0;
    return lap;
}

std::optional<PlayClock::Lap> PlayClock::Due(Clock::time_point now) {
    if (!running() || now - since_ < kSaveEvery) return std::nullopt;
    return Take(now);
}

Result<void> ClearPlayTime(const fs::path& file) {
    std::error_code missing;
    if (!fs::exists(file, missing)) return {};
    const FileLock lock(file);
    if (!lock) return fail(runtime::ErrnoMessage("lock " + file.string(), errno));
    std::error_code error;
    fs::remove(file, error);
    if (error) return fail("remove " + file.string() + ": " + error.message());
    return {};
}

}
