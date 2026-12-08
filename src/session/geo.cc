// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/geo.h"

#include <algorithm>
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
constexpr std::string_view kEllipsis = "…";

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
    if (SanitizePlace(place).empty()) place = StringField(document, "region");
    const std::string country = SanitizePlace(StringField(document, "country"), kLongestCountry);
    if (country.empty()) return SanitizePlace(place);
    place = SanitizePlace(place, kLongestPlace - 2 - std::min(country.size(), kLongestPlace / 2));
    return place.empty() ? country : place + ", " + country;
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
        if (place.empty() || when > now_s || now_s - when >= kLifetimeSeconds || key.size() > 64) continue;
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

GeoLookup::GeoLookup(GeoFetch fetch, std::filesystem::path cache_file, GeoDone done, WallClock wall_clock)
    : fetch_(std::move(fetch)),
      done_(std::move(done)),
      wall_clock_(wall_clock ? std::move(wall_clock) : WallClock([] { return std::int64_t{std::time(nullptr)}; })),
      cache_(std::move(cache_file)) {}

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
    ++newest_;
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
        GeoResult result{generation, server, {}, {}, false};
        const std::string key = GeoKey(server);
        const std::int64_t now = wall_clock_();
        if (std::optional<std::string> cached = cache_.Find(key, now)) {
            result.place = std::move(*cached);
            result.cached = true;
        } else if (Result<std::string> body = fetch_(IpInfoUrl(server), cancel_)) {
            result.place = ParseIpInfoPlace(*body);
            if (result.place.empty()) result.error = "no place in the reply";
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
