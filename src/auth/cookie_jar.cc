// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/auth/cookie_jar.h"

#include <cstdint>
#include <limits>
#include <utility>

#include <nlohmann/json.hpp>

#include "nightcap/auth/private_file.h"
#include "nightcap/auth/secure_string.h"

namespace nightcap::auth {
namespace {

using Json = nlohmann::json;

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

bool valid_name(std::string_view name) {
    if (name.empty()) return false;
    for (const char c : name) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte < 0x21 || byte > 0x7e || c == '=' || c == ';' || c == ',') return false;
    }
    return true;
}

// ';' is kept: Studio saves its cookie list as ".ROBLOSECURITY;rbx-ip2;", and Apple's store keeps any value.
bool valid_value(std::string_view value) {
    for (const char c : value) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte < 0x20 || byte == 0x7f) return false;
    }
    return true;
}

bool keep(Cookie& cookie) {
    for (char& c : cookie.domain) c = lower(c);
    if (cookie.domain.empty() || !cookie.path.starts_with('/')) return false;
    if (!valid_name(cookie.name) || !valid_value(cookie.value)) return false;
    if (cookie.name.size() + 1 + cookie.value.size() > kCookieSizeLimit) return false;
    if (cookie.name == kSignInCookie && !cookie.value.empty()) return false;
    return cookie.expires >= 0;
}

bool valid_utf8(std::string_view text) {
    std::size_t i = 0;
    while (i < text.size()) {
        const auto lead = static_cast<unsigned char>(text[i]);
        std::size_t length = 0;
        std::uint32_t point = 0;
        if (lead < 0x80) {
            ++i;
            continue;
        } else if ((lead & 0xe0) == 0xc0) {
            length = 2;
            point = lead & 0x1fu;
        } else if ((lead & 0xf0) == 0xe0) {
            length = 3;
            point = lead & 0x0fu;
        } else if ((lead & 0xf8) == 0xf0) {
            length = 4;
            point = lead & 0x07u;
        } else {
            return false;
        }
        if (i + length > text.size()) return false;
        for (std::size_t k = 1; k < length; ++k) {
            const auto next = static_cast<unsigned char>(text[i + k]);
            if ((next & 0xc0) != 0x80) return false;
            point = point << 6 | (next & 0x3fu);
        }
        const std::uint32_t smallest = length == 2 ? 0x80 : length == 3 ? 0x800 : 0x10000;
        if (point < smallest || point > 0x10ffff || (point >= 0xd800 && point <= 0xdfff)) return false;
        i += length;
    }
    return true;
}

bool serializable(const Cookie& cookie) {
    return valid_utf8(cookie.name) && valid_utf8(cookie.value) && valid_utf8(cookie.domain) && valid_utf8(cookie.path);
}

bool read_string(const Json& entry, const char* field, std::string& out) {
    const auto found = entry.find(field);
    if (found == entry.end()) return true;
    if (!found->is_string()) return false;
    out = found->get_ref<const std::string&>();
    return true;
}

bool read_bool(const Json& entry, const char* field, bool& out) {
    const auto found = entry.find(field);
    if (found == entry.end()) return true;
    if (!found->is_boolean()) return false;
    out = found->get<bool>();
    return true;
}

bool read_expires(const Json& entry, std::int64_t& out) {
    const auto found = entry.find("expires");
    if (found == entry.end()) return true;
    if (found->is_number_unsigned()) {
        const auto value = found->get<std::uint64_t>();
        if (value > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) return false;
        out = static_cast<std::int64_t>(value);
        return true;
    }
    if (found->is_number_integer()) {
        out = found->get<std::int64_t>();
        return out >= 0;
    }
    return false;
}

void wipe_json(Json& node) {
    if (node.is_string()) {
        wipe(node.get_ref<std::string&>());
    } else if (node.is_structured()) {
        for (Json& child : node) wipe_json(child);
    }
}

}

CookieJar::CookieJar(CookieJar&& other) noexcept : cookies_(std::move(other.cookies_)) { other.cookies_.clear(); }

CookieJar& CookieJar::operator=(CookieJar&& other) noexcept {
    if (this != &other) {
        wipe_all();
        cookies_ = std::move(other.cookies_);
        other.cookies_.clear();
    }
    return *this;
}

CookieJar::~CookieJar() { wipe_all(); }

void CookieJar::wipe_all() noexcept {
    for (Cookie& cookie : cookies_) wipe(cookie.value);
    cookies_.clear();
}

CookieJar CookieJar::parse(std::string_view json) {
    CookieJar jar;
    Json document = Json::parse(json, nullptr, false);
    if (document.is_discarded() || !document.is_object()) {
        wipe_json(document);
        return jar;
    }
    const auto list = document.find("cookies");
    if (list == document.end() || !list->is_array()) {
        wipe_json(document);
        return jar;
    }
    for (const Json& entry : *list) {
        if (jar.cookies_.size() >= kCookieJarLimit) break;
        if (!entry.is_object()) continue;
        Cookie cookie;
        const bool typed = read_string(entry, "name", cookie.name) && read_string(entry, "value", cookie.value) &&
                           read_string(entry, "domain", cookie.domain) && read_string(entry, "path", cookie.path) &&
                           read_bool(entry, "host_only", cookie.host_only) &&
                           read_bool(entry, "secure", cookie.secure) && read_expires(entry, cookie.expires);
        if (typed && keep(cookie)) {
            jar.cookies_.push_back(std::move(cookie));
        } else {
            wipe(cookie.value);
        }
    }
    wipe_json(document);
    return jar;
}

std::string CookieJar::serialize() const {
    Json list = Json::array();
    for (const Cookie& cookie : cookies_) {
        if (!serializable(cookie)) continue;
        Json entry = Json::object();
        entry["name"] = cookie.name;
        entry["value"] = cookie.value;
        entry["domain"] = cookie.domain;
        entry["path"] = cookie.path;
        entry["host_only"] = cookie.host_only;
        entry["secure"] = cookie.secure;
        entry["expires"] = cookie.expires;
        list.push_back(std::move(entry));
    }
    Json document = Json::object();
    document["version"] = 1;
    document["cookies"] = std::move(list);
    std::string text = document.dump();
    wipe_json(document);
    return text;
}

void CookieJar::replace(std::vector<Cookie> cookies, std::int64_t now) {
    wipe_all();
    for (Cookie& cookie : cookies) {
        if (cookie.name == kSignInCookie) wipe(cookie.value);
        const bool expired = cookie.expires != 0 && cookie.expires <= now;
        if (cookies_.size() < kCookieJarLimit && !expired && keep(cookie)) {
            cookies_.push_back(std::move(cookie));
        } else {
            wipe(cookie.value);
        }
    }
}

Result<std::optional<std::string>> read_studio_sign_in(const std::filesystem::path& jar_file) {
    constexpr std::string_view kUser = "/RobloxStudioAuth/userid";
    constexpr std::string_view kSignIn = "/RobloxStudioAuth/.ROBLOSECURITY";
    Result<PrivateRead> read = read_private_file(jar_file);
    if (!read) return fail("Studio's cookies could not be read: " + read.error().message);
    const CookieJar jar = CookieJar::parse(read->bytes);
    wipe(read->bytes);

    const auto on_roblox = [](const Cookie& cookie) {
        std::string_view domain = cookie.domain;
        if (domain.starts_with('.')) domain.remove_prefix(1);
        return domain == "roblox.com" || domain.ends_with(".roblox.com");
    };
    std::string_view user;
    for (const Cookie& cookie : jar.cookies()) {
        if (cookie.name == kUser && on_roblox(cookie)) user = cookie.value;
    }
    const Cookie* only = nullptr;
    std::size_t count = 0;
    for (const Cookie& cookie : jar.cookies()) {
        const std::string_view name = cookie.name;
        // A ';' would end the value early in the request's Cookie header.
        if (!on_roblox(cookie) || !name.starts_with(kSignIn) || cookie.value.empty() || cookie.value.contains(';'))
            continue;
        if (name.substr(kSignIn.size()) == user) return std::optional<std::string>(cookie.value);
        only = &cookie;
        ++count;
    }
    // With no match for the user, only a lone sign-in is unambiguous.
    if (count == 1) return std::optional<std::string>(only->value);
    return std::optional<std::string>();
}

}
