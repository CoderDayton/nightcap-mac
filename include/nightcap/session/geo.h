// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/session/game_server.h"

namespace nightcap::session {

inline constexpr std::size_t kLongestPlace = 48;

std::string SanitizePlace(std::string_view text, std::size_t longest = kLongestPlace);
std::string ParseIpInfoPlace(std::string_view json);
std::string GeoKey(const Endpoint& server);
std::string IpInfoUrl(const Endpoint& server);

// A downloaded list of Roblox server blocks, matched locally so no address leaves the machine.
struct ServerListSource {
    std::string_view url;
    std::string_view name;
    std::int64_t refresh_seconds = 0;
};

// Blocks Nightcap placed by measurement; asked before the community list.
inline constexpr ServerListSource kNightcapServerList{
    "https://gist.githubusercontent.com/CoderDayton/74581a0fcf4ef7c20823161e1d7a43ef/raw/server-locations.json",
    "Nightcap server list", 24 * 3600};
inline constexpr ServerListSource kCommunityServerList{
    "https://raw.githubusercontent.com/Maneetbal/roblox-server-locations/main/database.json", "community server list",
    7 * 24 * 3600};
inline constexpr std::size_t kLongestServerList = 4U << 20;
inline constexpr std::size_t kMostServerRanges = 50000;

struct ServerRange {
    std::uint32_t network = 0;  // Host byte order.
    int prefix = 0;
    std::string place;
    bool stun = false;  // Roblox answers STUN in this block; only Nightcap's list says so.
};

// Accepts a JSON array of {cdir|cidr, city, country} objects, or the same objects one after another.
std::vector<ServerRange> ParseServerList(std::string_view text);
std::string FindServerPlace(const std::vector<ServerRange>& ranges, const Endpoint& server);
// A same-city block with a STUN server, for a server whose own block has none.
std::optional<Endpoint> FindStunBlock(const std::vector<ServerRange>& ranges, const Endpoint& server);
std::string CountryCode(std::string_view country);

class GeoCache {
public:
    static constexpr std::int64_t kLifetimeSeconds = 7 * 24 * 3600;
    static constexpr std::size_t kMaximumEntries = 512;

    explicit GeoCache(std::filesystem::path file = {});

    void Load(std::int64_t now_s);
    std::optional<std::string> Find(const std::string& key, std::int64_t now_s) const;
    Result<void> Store(const std::string& key, const std::string& place, std::int64_t now_s);
    std::size_t size() const { return entries_.size(); }

private:
    struct Entry {
        std::string place;
        std::int64_t at = 0;
    };

    std::filesystem::path file_;
    std::map<std::string, Entry, std::less<>> entries_;
};

using GeoFetch = std::function<Result<std::string>(const std::string& url, const std::atomic<bool>& cancel)>;

// Downloads the list once per its refresh time, retries hourly and keeps the last copy when a download fails.
class ServerLocationList {
public:
    static constexpr std::int64_t kRetrySeconds = 3600;

    explicit ServerLocationList(ServerListSource source, std::filesystem::path file = {});

    std::string Find(const Endpoint& server, std::int64_t now_s, const GeoFetch& fetch,
                     const std::atomic<bool>& cancel);
    // Answers from the ranges Find left; never downloads.
    std::optional<Endpoint> StunBlockFor(const Endpoint& server) const { return FindStunBlock(ranges_, server); }
    std::size_t size() const { return ranges_.size(); }

private:
    void Load();
    void Refresh(std::int64_t now_s, const GeoFetch& fetch, const std::atomic<bool>& cancel);

    ServerListSource source_;
    std::filesystem::path file_;
    bool loaded_ = false;
    std::int64_t fetched_at_ = 0;
    std::int64_t tried_at_ = 0;
    std::vector<ServerRange> ranges_;
};

struct GeoResult {
    std::uint64_t generation = 0;
    Endpoint server;
    std::string place;
    std::string error;
    std::string source = "none";  // nightcap, community, ipinfo or none.
    std::optional<Endpoint> stun_block;
};

// "  [server-info] server=203.0.113.x source=nightcap location=Manila, PH"; the place goes last, as it has spaces.
std::string DescribePlace(const GeoResult& result);

using GeoDone = std::function<void(const GeoResult&)>;
using WallClock = std::function<std::int64_t()>;

class GeoLookup {
public:
    GeoLookup(GeoFetch fetch, std::filesystem::path cache_file, GeoDone done, WallClock wall_clock = {});
    ~GeoLookup();
    GeoLookup(const GeoLookup&) = delete;
    GeoLookup& operator=(const GeoLookup&) = delete;

    void Request(std::uint64_t generation, const Endpoint& server);
    void Drop();

private:
    void Run();

    GeoFetch fetch_;
    GeoDone done_;
    WallClock wall_clock_;
    GeoCache cache_;
    ServerLocationList nightcap_list_;
    ServerLocationList community_list_;
    std::mutex lock_;
    std::condition_variable wake_;
    std::optional<std::pair<std::uint64_t, Endpoint>> pending_;
    std::uint64_t newest_ = 0;
    std::atomic<bool> cancel_{false};
    bool stopping_ = false;
    std::thread worker_;
};

}
