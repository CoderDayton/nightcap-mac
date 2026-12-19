// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/geo.h"

#include <arpa/inet.h>

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <ctime>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "nightcap/runtime/text_file.h"

namespace nightcap::session {
namespace {

using Json = nlohmann::json;

constexpr std::size_t kLongestCountry = 8;
constexpr std::size_t kLongestCacheFile = 256 * 1024;
// The cached list's layout; a copy in any other is fetched again.
constexpr int kListFormat = 2;
constexpr std::string_view kEllipsis = "…";
// What ipinfo.io answers for Roblox blocks it cannot place: Roblox's head office.
constexpr std::string_view kRobloxHeadOffice = "San Mateo, US";

struct Country {
    std::string_view name;
    std::string_view code;
};

constexpr Country kCountries[] = {
    {"Argentina", "AR"},
    {"Australia", "AU"},
    {"Austria", "AT"},
    {"Belgium", "BE"},
    {"Brazil", "BR"},
    {"Canada", "CA"},
    {"Chile", "CL"},
    {"Colombia", "CO"},
    {"Denmark", "DK"},
    {"Finland", "FI"},
    {"France", "FR"},
    {"Germany", "DE"},
    {"Greece", "GR"},
    {"Hong Kong", "HK"},
    {"India", "IN"},
    {"Indonesia", "ID"},
    {"Ireland", "IE"},
    {"Israel", "IL"},
    {"Italy", "IT"},
    {"Japan", "JP"},
    {"Malaysia", "MY"},
    {"Mexico", "MX"},
    {"Netherlands", "NL"},
    {"New Zealand", "NZ"},
    {"Norway", "NO"},
    {"Peru", "PE"},
    {"Philippines", "PH"},
    {"Poland", "PL"},
    {"Portugal", "PT"},
    {"Qatar", "QA"},
    {"Saudi Arabia", "SA"},
    {"Singapore", "SG"},
    {"South Africa", "ZA"},
    {"South Korea", "KR"},
    {"Spain", "ES"},
    {"Sweden", "SE"},
    {"Switzerland", "CH"},
    {"Taiwan", "TW"},
    {"Thailand", "TH"},
    {"Turkey", "TR"},
    {"United Arab Emirates", "AE"},
    {"United Kingdom", "GB"},
    {"United States", "US"},
    {"Vietnam", "VN"},
};

bool Hidden(char32_t code) {
    return code < 0x20 || (code >= 0x7f && code <= 0x9f) || (code >= 0x200b && code <= 0x200f) ||
           (code >= 0x202a && code <= 0x202e) || (code >= 0x2066 && code <= 0x2069) || code == 0xfeff;
}

std::optional<std::pair<char32_t, std::size_t>> DecodeOne(std::string_view text) {
    const auto lead = static_cast<unsigned char>(text[0]);
    std::size_t length = 0;
    char32_t code = 0;
    if (lead < 0x80) return std::pair{char32_t{lead}, std::size_t{1}};
    if ((lead & 0xe0) == 0xc0) {
        length = 2;
        code = lead & 0x1fU;
    } else if ((lead & 0xf0) == 0xe0) {
        length = 3;
        code = lead & 0x0fU;
    } else if ((lead & 0xf8) == 0xf0) {
        length = 4;
        code = lead & 0x07U;
    } else {
        return std::nullopt;
    }
    if (text.size() < length) return std::nullopt;
    for (std::size_t i = 1; i < length; ++i) {
        const auto next = static_cast<unsigned char>(text[i]);
        if ((next & 0xc0) != 0x80) return std::nullopt;
        code = (code << 6) | (next & 0x3fU);
    }
    constexpr char32_t kSmallest[] = {0, 0, 0x80, 0x800, 0x10000};
    if (code < kSmallest[length] || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff)) return std::nullopt;
    return std::pair{code, length};
}

std::string StringField(const Json& json, const char* name) {
    const auto found = json.find(name);
    return found != json.end() && found->is_string() ? found->get<std::string>() : std::string{};
}

std::string JoinPlace(std::string place, std::string_view country_text) {
    const std::string country = SanitizePlace(country_text, kLongestCountry);
    if (country.empty()) return SanitizePlace(place);
    place = SanitizePlace(place, kLongestPlace - 2 - std::min(country.size(), kLongestPlace / 2));
    return place.empty() ? country : place + ", " + country;
}

std::optional<std::uint32_t> ParseV4(std::string_view text) {
    if (text.empty() || text.size() >= INET_ADDRSTRLEN) return std::nullopt;
    const std::string copy(text);
    in_addr parsed{};
    if (inet_pton(AF_INET, copy.c_str(), &parsed) != 1) return std::nullopt;
    return ntohl(parsed.s_addr);
}

std::uint32_t Mask(int prefix) { return prefix == 0 ? 0 : ~std::uint32_t{0} << (32 - prefix); }

std::optional<ServerRange> ParseBlock(std::string_view cidr) {
    const std::size_t slash = cidr.find('/');
    if (slash == std::string_view::npos) return std::nullopt;
    const std::optional<std::uint32_t> network = ParseV4(cidr.substr(0, slash));
    const std::string_view digits = cidr.substr(slash + 1);
    int prefix = 0;
    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), prefix);
    // Wider than a /8 is no single site.
    if (!network || error != std::errc() || end != digits.data() + digits.size() || prefix < 8 || prefix > 32) {
        return std::nullopt;
    }
    return ServerRange{*network & Mask(prefix), prefix, {}};
}

std::string BlockText(const ServerRange& range) {
    in_addr address{};
    address.s_addr = htonl(range.network);
    char text[INET_ADDRSTRLEN] = {};
    inet_ntop(AF_INET, &address, text, sizeof text);
    return std::string(text) + "/" + std::to_string(range.prefix);
}

std::filesystem::path Beside(const std::filesystem::path& file, const char* name) {
    return file.empty() ? std::filesystem::path{} : file.parent_path() / name;
}

std::vector<std::string_view> Objects(std::string_view text) {
    std::vector<std::string_view> out;
    int depth = 0;
    bool quoted = false;
    bool escaped = false;
    std::size_t start = 0;
    for (std::size_t i = 0; i < text.size() && out.size() < kMostServerRanges; ++i) {
        const char c = text[i];
        if (quoted) {
            if (escaped) {
                escaped = false;
            } else if (c == '\\') {
                escaped = true;
            } else if (c == '"') {
                quoted = false;
            }
        } else if (c == '"') {
            quoted = true;
        } else if (c == '{') {
            if (depth++ == 0) start = i;
        } else if (c == '}' && depth > 0 && --depth == 0) {
            out.push_back(text.substr(start, i - start + 1));
        }
    }
    return out;
}

const ServerRange* BestRange(const std::vector<ServerRange>& ranges, const Endpoint& server) {
    if (server.family != Endpoint::Family::kV4) return nullptr;
    std::uint32_t host = 0;
    for (std::size_t i = 0; i < 4; ++i) host = (host << 8) | server.address[i];
    const ServerRange* best = nullptr;
    for (const ServerRange& range : ranges) {
        if ((host & Mask(range.prefix)) == range.network && (best == nullptr || range.prefix > best->prefix)) {
            best = &range;
        }
    }
    return best;
}

}

std::string SanitizePlace(std::string_view text, std::size_t longest) {
    std::vector<std::string_view> kept;
    while (!text.empty()) {
        const auto decoded = DecodeOne(text);
        if (!decoded) {
            text.remove_prefix(1);
            continue;
        }
        if (!Hidden(decoded->first)) kept.push_back(text.substr(0, decoded->second));
        text.remove_prefix(decoded->second);
    }
    while (!kept.empty() && kept.front() == " ") kept.erase(kept.begin());
    while (!kept.empty() && kept.back() == " ") kept.pop_back();
    const bool cut = kept.size() > longest;
    if (cut) kept.resize(longest > 0 ? longest - 1 : 0);
    while (cut && !kept.empty() && kept.back() == " ") kept.pop_back();
    std::string out;
    for (const std::string_view piece : kept) out += piece;
    if (cut && longest > 0) out += kEllipsis;
    return out;
}

std::string ParseIpInfoPlace(std::string_view json) {
    const Json document = Json::parse(json, nullptr, false);
    if (document.is_discarded() || !document.is_object()) return {};
    if (const auto bogon = document.find("bogon");
        bogon != document.end() && bogon->is_boolean() && bogon->get<bool>()) {
        return {};
    }
    std::string place = StringField(document, "city");
    if (place == "San Mateo" && StringField(document, "org").rfind("AS22697 ", 0) == 0) return {};
    if (SanitizePlace(place).empty()) place = StringField(document, "region");
    return JoinPlace(std::move(place), StringField(document, "country"));
}

std::string GeoKey(const Endpoint& server) {
    Endpoint prefix = server;
    prefix.port = 0;
    if (server.family == Endpoint::Family::kV4) {
        prefix.address[3] = 0;
        return prefix.AddressText() + "/24";
    }
    for (std::size_t i = 6; i < prefix.address.size(); ++i) prefix.address[i] = 0;
    return prefix.AddressText() + "/48";
}

std::string IpInfoUrl(const Endpoint& server) { return "https://ipinfo.io/" + server.AddressText() + "/json"; }

std::string CountryCode(std::string_view country) {
    for (const Country& known : kCountries) {
        if (known.name == country) return std::string(known.code);
    }
    return std::string(country);
}

std::vector<ServerRange> ParseServerList(std::string_view text) {
    std::vector<ServerRange> out;
    if (text.size() > kLongestServerList) return out;
    for (const std::string_view piece : Objects(text)) {
        const Json entry = Json::parse(piece, nullptr, false);
        if (entry.is_discarded() || !entry.is_object()) continue;
        std::string block = StringField(entry, "cidr");
        if (block.empty()) block = StringField(entry, "cdir");
        std::optional<ServerRange> range = ParseBlock(block);
        if (!range) continue;
        std::string city = StringField(entry, "city");
        if (SanitizePlace(city).empty()) city = StringField(entry, "region");
        range->place = JoinPlace(std::move(city), CountryCode(StringField(entry, "country")));
        if (range->place.empty()) continue;
        range->stun = !StringField(entry, "pop").empty();
        out.push_back(std::move(*range));
    }
    return out;
}

std::string FindServerPlace(const std::vector<ServerRange>& ranges, const Endpoint& server) {
    const ServerRange* best = BestRange(ranges, server);
    return best != nullptr ? best->place : std::string{};
}

std::optional<Endpoint> FindStunBlock(const std::vector<ServerRange>& ranges, const Endpoint& server) {
    const ServerRange* best = BestRange(ranges, server);
    if (best == nullptr || best->stun) return std::nullopt;
    // Same-city blocks measure within about 3 ms of each other.
    const auto sibling = std::ranges::find_if(
        ranges, [best](const ServerRange& range) { return range.stun && range.place == best->place; });
    if (sibling == ranges.end()) return std::nullopt;
    Endpoint block;
    for (std::size_t i = 0; i < 4; ++i) block.address[i] = static_cast<std::uint8_t>(sibling->network >> (24 - 8 * i));
    return block;
}

ServerLocationList::ServerLocationList(ServerListSource source, std::filesystem::path file)
    : source_(source), file_(std::move(file)) {}

std::string ServerLocationList::Find(const Endpoint& server, std::int64_t now_s, const GeoFetch& fetch,
                                     const std::atomic<bool>& cancel) {
    if (!loaded_) Load();
    Refresh(now_s, fetch, cancel);
    return FindServerPlace(ranges_, server);
}

void ServerLocationList::Load() {
    loaded_ = true;
    if (file_.empty()) return;
    const runtime::TextRead read = runtime::ReadTextFile(file_, true, kLongestServerList);
    if (!read || read.missing) return;
    const Json document = Json::parse(read.text, nullptr, false);
    if (document.is_discarded() || !document.is_object()) return;
    const auto format = document.find("format");
    const auto fetched = document.find("fetched");
    const auto ranges = document.find("ranges");
    if (format == document.end() || !format->is_number_integer() || format->get<std::int64_t>() != kListFormat ||
        fetched == document.end() || !fetched->is_number_integer() || ranges == document.end() || !ranges->is_array()) {
        return;
    }
    for (const Json& entry : *ranges) {
        if (ranges_.size() >= kMostServerRanges) break;
        if (!entry.is_array() || entry.size() < 2 || entry.size() > 3 || !entry[0].is_string() ||
            !entry[1].is_string() || (entry.size() == 3 && !entry[2].is_boolean())) {
            continue;
        }
        std::optional<ServerRange> range = ParseBlock(entry[0].get<std::string>());
        std::string place = SanitizePlace(entry[1].get<std::string>());
        if (!range || place.empty()) continue;
        range->place = std::move(place);
        range->stun = entry.size() == 3 && entry[2].get<bool>();
        ranges_.push_back(std::move(*range));
    }
    fetched_at_ = fetched->get<std::int64_t>();
}

void ServerLocationList::Refresh(std::int64_t now_s, const GeoFetch& fetch, const std::atomic<bool>& cancel) {
    const bool stale = ranges_.empty() || fetched_at_ > now_s || now_s - fetched_at_ >= source_.refresh_seconds;
    const bool may_try = tried_at_ == 0 || tried_at_ > now_s || now_s - tried_at_ >= kRetrySeconds;
    if (!stale || !may_try || !fetch) return;
    tried_at_ = now_s;
    const Result<std::string> body = fetch(std::string(source_.url), cancel);
    std::vector<ServerRange> fresh = body ? ParseServerList(*body) : std::vector<ServerRange>{};
    const std::string name(source_.name);
    if (fresh.empty()) {
        std::fprintf(stderr, "  [server-info] %s not downloaded (%s); %s\n", name.c_str(),
                     body ? "no servers in it" : body.error().message.c_str(),
                     ranges_.empty() ? "skipping it" : "keeping the last copy");
        return;
    }
    ranges_ = std::move(fresh);
    fetched_at_ = now_s;
    std::fprintf(stderr, "  [server-info] %s: %zu blocks\n", name.c_str(), ranges_.size());
    if (file_.empty()) return;
    Json stored = Json::array();
    for (const ServerRange& range : ranges_) {
        Json row = {BlockText(range), range.place};
        if (range.stun) row.push_back(true);
        stored.push_back(std::move(row));
    }
    const Json document = {{"format", kListFormat}, {"fetched", now_s}, {"ranges", std::move(stored)}};
    Result<void> written = runtime::EnsurePrivateDirectory(file_.parent_path(), runtime::ExistingDirectory::kKeepMode);
    if (written) written = runtime::AtomicWritePrivate(file_, document.dump());
    if (!written)
        std::fprintf(stderr, "  [server-info] %s not cached: %s\n", name.c_str(), written.error().message.c_str());
}

GeoCache::GeoCache(std::filesystem::path file) : file_(std::move(file)) {}

void GeoCache::Load(std::int64_t now_s) {
    entries_.clear();
    if (file_.empty()) return;
    const runtime::TextRead read = runtime::ReadTextFile(file_, true, kLongestCacheFile);
    if (!read || read.missing) return;
    const Json document = Json::parse(read.text, nullptr, false);
    if (document.is_discarded() || !document.is_object()) return;
    const auto places = document.find("places");
    if (places == document.end() || !places->is_object()) return;
    for (const auto& [key, value] : places->items()) {
        if (!value.is_object()) continue;
        const auto at = value.find("at");
        if (at == value.end() || !at->is_number_integer()) continue;
        const std::int64_t when = at->get<std::int64_t>();
        std::string place = SanitizePlace(StringField(value, "place"));
        if (place.empty() || place == kRobloxHeadOffice || when > now_s || now_s - when >= kLifetimeSeconds ||
            key.size() > 64)
            continue;
        entries_[key] = Entry{std::move(place), when};
    }
}

std::optional<std::string> GeoCache::Find(const std::string& key, std::int64_t now_s) const {
    const auto found = entries_.find(key);
    if (found == entries_.end() || now_s - found->second.at >= kLifetimeSeconds || found->second.at > now_s) {
        return std::nullopt;
    }
    return found->second.place;
}

Result<void> GeoCache::Store(const std::string& key, const std::string& place, std::int64_t now_s) {
    entries_[key] = Entry{place, now_s};
    for (auto it = entries_.begin(); it != entries_.end();) {
        it = now_s - it->second.at >= kLifetimeSeconds ? entries_.erase(it) : std::next(it);
    }
    while (entries_.size() > kMaximumEntries) {
        auto oldest = entries_.begin();
        for (auto it = entries_.begin(); it != entries_.end(); ++it) {
            if (it->second.at < oldest->second.at) oldest = it;
        }
        entries_.erase(oldest);
    }
    if (file_.empty()) return {};
    Json places = Json::object();
    for (const auto& [name, entry] : entries_) places[name] = {{"place", entry.place}, {"at", entry.at}};
    const Json document = {{"version", 1}, {"places", std::move(places)}};
    NIGHTCAP_TRY_VOID(runtime::EnsurePrivateDirectory(file_.parent_path(), runtime::ExistingDirectory::kKeepMode));
    return runtime::AtomicWritePrivate(file_, document.dump());
}

std::string DescribePlace(const GeoResult& result) {
    std::string place = result.place;
    if (place.empty()) place = result.error.empty() ? "unknown" : "unknown (" + result.error + ")";
    return "  [server-info] server=" + result.server.RedactedAddress() + " source=" + result.source +
           " location=" + place;
}

GeoLookup::GeoLookup(GeoFetch fetch, std::filesystem::path cache_file, GeoDone done, WallClock wall_clock)
    : fetch_(std::move(fetch)),
      done_(std::move(done)),
      wall_clock_(wall_clock ? std::move(wall_clock) : WallClock([] { return std::int64_t{std::time(nullptr)}; })),
      cache_(cache_file),
      nightcap_list_(kNightcapServerList, Beside(cache_file, "nightcap-server-locations.json")),
      community_list_(kCommunityServerList, Beside(cache_file, "server-locations.json")) {}

GeoLookup::~GeoLookup() {
    {
        const std::lock_guard guard(lock_);
        stopping_ = true;
        cancel_ = true;
    }
    wake_.notify_all();
    if (worker_.joinable()) worker_.join();
}

void GeoLookup::Request(std::uint64_t generation, const Endpoint& server) {
    {
        const std::lock_guard guard(lock_);
        if (generation < newest_ || stopping_) return;
        newest_ = generation;
        pending_ = std::pair{generation, server};
        cancel_ = true;
        if (!worker_.joinable()) worker_ = std::thread([this] { Run(); });
    }
    wake_.notify_all();
}

void GeoLookup::Drop() {
    const std::lock_guard guard(lock_);
    pending_.reset();
    cancel_ = true;
}

void GeoLookup::Run() {
    cache_.Load(wall_clock_());
    std::unique_lock guard(lock_);
    for (;;) {
        wake_.wait(guard, [this] { return stopping_ || pending_.has_value(); });
        if (stopping_) return;
        const auto [generation, server] = *pending_;
        pending_.reset();
        cancel_ = false;
        guard.unlock();
        GeoResult result{generation, server, {}, {}, "none", {}};
        const std::string key = GeoKey(server);
        const std::int64_t now = wall_clock_();
        if (std::string measured = nightcap_list_.Find(server, now, fetch_, cancel_); !measured.empty()) {
            result.place = std::move(measured);
            result.source = "nightcap";
            result.stun_block = nightcap_list_.StunBlockFor(server);
        } else if (std::string listed = community_list_.Find(server, now, fetch_, cancel_); !listed.empty()) {
            result.place = std::move(listed);
            result.source = "community";
            result.stun_block = community_list_.StunBlockFor(server);
        } else if (std::optional<std::string> cached = cache_.Find(key, now)) {
            result.place = std::move(*cached);
            result.source = "ipinfo";
        } else if (Result<std::string> body = fetch_(IpInfoUrl(server), cancel_)) {
            result.place = ParseIpInfoPlace(*body);
            if (result.place.empty()) {
                result.error = "no place in the reply";
            } else {
                result.source = "ipinfo";
            }
            if (!result.place.empty() && !cancel_) {
                if (Result<void> stored = cache_.Store(key, result.place, now); !stored) {
                    std::fprintf(stderr, "  [server-info] location cache: %s\n", stored.error().message.c_str());
                }
            }
        } else {
            result.error = body.error().message;
        }
        guard.lock();
        if (stopping_) return;
        if (cancel_ || generation != newest_) continue;
        guard.unlock();
        done_(result);
        guard.lock();
    }
}

}
