// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/webview/roblox_url.h"

#include <algorithm>

namespace nightcap::webview {
namespace {

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

bool iequals(std::string_view a, std::string_view b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return lower(x) == lower(y); });
}

std::string lowered(std::string_view text) {
    std::string out(text);
    for (char& c : out) c = lower(c);
    return out;
}

bool is_alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool is_digit(char c) { return c >= '0' && c <= '9'; }

int hex_value(char c) {
    if (is_digit(c)) return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool has_control_bytes(std::string_view text) {
    return std::any_of(text.begin(), text.end(), [](char c) {
        const auto byte = static_cast<unsigned char>(c);
        return byte < 0x20 || byte == 0x7F;
    });
}

std::optional<unsigned> port_number(std::string_view port) {
    if (port.empty() || port.size() > 5) return std::nullopt;
    unsigned value = 0;
    for (char c : port) {
        if (!is_digit(c)) return std::nullopt;
        value = value * 10 + static_cast<unsigned>(c - '0');
    }
    if (value > 65535) return std::nullopt;
    return value;
}

bool default_https_port(const Url& url) {
    if (!url.port) return true;
    const auto number = port_number(*url.port);
    return number && *number == 443;
}

bool segment_is_safe(std::string_view segment) {
    std::string decoded;
    for (std::size_t i = 0; i < segment.size(); ++i) {
        char c = segment[i];
        if (c == '%') {
            if (i + 2 >= segment.size()) return false;
            const int high = hex_value(segment[i + 1]);
            const int low = hex_value(segment[i + 2]);
            if (high < 0 || low < 0) return false;
            c = static_cast<char>(high * 16 + low);
            if (c == '/' || c == '\\') return false;
            i += 2;
        }
        const auto byte = static_cast<unsigned char>(c);
        if (byte < 0x20 || byte == 0x7F || c == '\\') return false;
        decoded.push_back(c);
    }
    return decoded != "." && decoded != "..";
}

bool path_is_safe(std::string_view path) {
    std::size_t start = 0;
    for (;;) {
        const std::size_t end = path.find('/', start);
        if (!segment_is_safe(
                path.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start))) {
            return false;
        }
        if (end == std::string_view::npos) return true;
        start = end + 1;
    }
}

std::string host_of(const Url& url) { return url.host ? lowered(*url.host) : std::string(); }

}

std::optional<Url> parse_url(std::string_view text) {
    if (text.empty()) return std::nullopt;
    for (char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte <= 0x20 || byte >= 0x7F) return std::nullopt;
    }
    const std::size_t colon = text.find(':');
    if (colon == 0 || colon == std::string_view::npos || !is_alpha(text[0])) return std::nullopt;
    Url url;
    url.scheme = text.substr(0, colon);
    for (char c : url.scheme) {
        if (!is_alpha(c) && !is_digit(c) && c != '+' && c != '-' && c != '.') return std::nullopt;
    }
    std::string_view rest = text.substr(colon + 1);
    if (rest.starts_with("//")) {
        rest.remove_prefix(2);
        const std::size_t end = rest.find_first_of("/?#");
        std::string_view authority = rest.substr(0, end);
        rest = end == std::string_view::npos ? std::string_view() : rest.substr(end);
        if (const std::size_t at = authority.rfind('@'); at != std::string_view::npos) {
            url.userinfo = authority.substr(0, at);
            authority.remove_prefix(at + 1);
        }
        std::size_t port_colon = std::string_view::npos;
        if (authority.starts_with('[')) {
            const std::size_t close = authority.find(']');
            if (close == std::string_view::npos) return std::nullopt;
            if (close + 1 < authority.size()) {
                if (authority[close + 1] != ':') return std::nullopt;
                port_colon = close + 1;
            }
        } else {
            port_colon = authority.find(':');
            if (authority.find('[') != std::string_view::npos || authority.find(']') != std::string_view::npos) {
                return std::nullopt;
            }
        }
        url.host = authority.substr(0, port_colon);
        if (port_colon != std::string_view::npos) url.port = authority.substr(port_colon + 1);
    }
    const std::size_t fragment = rest.find('#');
    if (fragment != std::string_view::npos) {
        url.fragment = rest.substr(fragment + 1);
        rest = rest.substr(0, fragment);
    }
    const std::size_t query = rest.find('?');
    if (query != std::string_view::npos) {
        url.query = rest.substr(query + 1);
        rest = rest.substr(0, query);
    }
    url.path = rest;
    return url;
}

bool is_roblox_host(std::string_view host) {
    const std::string name = lowered(host);
    if (name.empty() || name.front() == '.' || name.find("..") != std::string::npos) return false;
    for (char c : name) {
        if (!is_alpha(c) && !is_digit(c) && c != '-' && c != '.') return false;
    }
    return name == "roblox.com" || (name.size() > 11 && name.ends_with(".roblox.com"));
}

Result<void> validate_host_url(std::string_view text) {
    if (text.empty() || text.size() > kMaxUrlBytes || has_control_bytes(text)) {
        return fail("webview URL is empty, oversized, or contains control bytes");
    }
    const std::optional<Url> url = parse_url(text);
    if (!url || !url->host || url->host->empty()) return fail("webview URL is malformed");
    if (!iequals(url->scheme, "https") || !is_roblox_host(*url->host)) {
        return fail("webview URL must use HTTPS on roblox.com");
    }
    if (url->userinfo) return fail("webview URL must not contain user information");
    if (url->port) {
        const auto number = port_number(*url->port);
        if (!number) return fail("webview URL contains an invalid port");
        if (*number != 443) return fail("webview URL must use the default HTTPS port");
    }
    if (!path_is_safe(url->path)) return fail("webview URL contains an unsafe path");
    return {};
}

Result<std::string> normalize_host_url(std::string_view input) {
    if (input.empty() || input.size() > kMaxUrlBytes || has_control_bytes(input)) {
        return fail("webview URL is empty, oversized, or contains control bytes");
    }
    std::string url(input);
    if (input.starts_with("www:")) {
        const std::string_view route = input.substr(4);
        if (route.empty() || route.front() == '/') return fail("webview internal Roblox route is invalid");
        url = "https://www.roblox.com/" + std::string(route);
    }
    NIGHTCAP_TRY_VOID(validate_host_url(url));
    return url;
}

PageAccess classify_navigation(std::string_view uri) {
    const std::optional<Url> url = parse_url(uri);
    if (!url) return PageAccess::kBlocked;
    if (iequals(url->scheme, "about")) {
        if (url->host) return PageAccess::kBlocked;
        if (url->path == "blank") return PageAccess::kAllowed;
        if (url->path == "srcdoc" && !url->query && !url->fragment) return PageAccess::kAllowed;
        return PageAccess::kBlocked;
    }
    if (!iequals(url->scheme, "https") || !url->host || url->host->empty() || url->userinfo ||
        !default_https_port(*url)) {
        return PageAccess::kBlocked;
    }
    return is_roblox_host(*url->host) ? PageAccess::kPrivileged : PageAccess::kAllowed;
}

bool is_launch_link(std::string_view uri) {
    if (uri.size() > kMaxUrlBytes || has_control_bytes(uri)) return false;
    const std::size_t colon = uri.find(':');
    if (colon == std::string_view::npos) return false;
    const std::string_view scheme = uri.substr(0, colon);
    return iequals(scheme, "roblox-player") || iequals(scheme, "roblox");
}

bool is_studio_auth_link(std::string_view uri) {
    if (uri.size() > kMaxUrlBytes || has_control_bytes(uri)) return false;
    const std::size_t colon = uri.find(':');
    return colon != std::string_view::npos && iequals(uri.substr(0, colon), "roblox-studio-auth");
}

bool is_studio_message(std::string_view uri) {
    if (uri.size() > kMaxUrlBytes || classify_navigation(uri) != PageAccess::kAllowed) return false;
    const std::optional<Url> url = parse_url(uri);
    return host_of(*url) == "studiomsgbus.rbx.com" && url->path == "/message";
}

namespace {

enum class Shape { kDigits, kWord, kUuid, kEncoded };
struct JoinField {
    std::string_view launcher_key;  // lowercase, as PlaceLauncher.ashx spells it
    std::string_view deeplink_key;
    Shape shape;
};
// In deeplink order; launchData goes last because the client's pattern reads it to the end.
constexpr JoinField kJoinFields[] = {
    {"placeid", "placeId", Shape::kDigits},
    {"userid", "userId", Shape::kDigits},
    {"gameid", "gameInstanceId", Shape::kWord},
    {"accesscode", "accessCode", Shape::kWord},
    {"linkcode", "linkCode", Shape::kWord},
    {"reservedserveraccesscode", "reservedServerAccessCode", Shape::kWord},
    {"joinattemptid", "joinAttemptId", Shape::kUuid},
    {"joinattemptorigin", "joinAttemptOrigin", Shape::kWord},
    {"referredbyplayerid", "referredByPlayerId", Shape::kDigits},
    {"eventid", "eventId", Shape::kDigits},
    {"launchdata", "launchData", Shape::kEncoded},
};

bool has_shape(std::string_view value, Shape shape) {
    if (value.empty()) return false;
    const auto all = [&](auto keep) { return std::ranges::all_of(value, keep); };
    const auto word = [](char c) {
        return is_digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '-';
    };
    switch (shape) {
    case Shape::kDigits: return value.size() <= 20 && all(is_digit);
    case Shape::kWord: return value.size() <= 256 && all(word);
    case Shape::kUuid:
        return value.size() == 36 && all([](char c) { return c == '-' || hex_value(c) >= 0; }) && value[8] == '-' &&
               value[13] == '-' && value[18] == '-' && value[23] == '-';
    case Shape::kEncoded:
        if (value.size() > 4096) return false;
        for (std::size_t i = 0; i < value.size(); ++i) {
            const char c = value[i];
            if (c == '%') {
                if (i + 2 >= value.size() || hex_value(value[i + 1]) < 0 || hex_value(value[i + 2]) < 0) return false;
                i += 2;
            } else if (!word(c) && c != '.' && c != '~' && c != '+') {
                return false;
            }
        }
        return true;
    }
    return false;
}

std::optional<std::string> percent_decoded(std::string_view text) {
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '%') {
            out.push_back(text[i]);
            continue;
        }
        const int high = i + 2 < text.size() ? hex_value(text[i + 1]) : -1;
        const int low = high >= 0 ? hex_value(text[i + 2]) : -1;
        if (low < 0) return std::nullopt;
        out.push_back(static_cast<char>(high * 16 + low));
        i += 2;
    }
    return out;
}

// The query of the PlaceLauncher.ashx URL inside a roblox-player link.
std::optional<std::string> launcher_query(std::string_view link) {
    std::string_view rest = link.substr(link.find(':') + 1);
    while (!rest.empty()) {
        const std::size_t plus = rest.find('+');
        const std::string_view part = rest.substr(0, plus);
        rest = plus == std::string_view::npos ? std::string_view() : rest.substr(plus + 1);
        constexpr std::string_view kKey = "placelauncherurl:";
        if (part.size() < kKey.size() || lowered(part.substr(0, kKey.size())) != kKey) continue;
        const auto url = percent_decoded(part.substr(kKey.size()));
        if (!url || has_control_bytes(*url)) return std::nullopt;
        const std::size_t question = url->find('?');
        if (question == std::string::npos) return std::nullopt;
        return url->substr(question + 1);
    }
    return std::nullopt;
}

}

std::optional<std::string> in_app_join_link(std::string_view uri) {
    if (!is_launch_link(uri)) return std::nullopt;
    if (iequals(uri.substr(0, uri.find(':')), "roblox")) return std::string(uri);
    const auto query = launcher_query(uri);
    if (!query) return std::nullopt;

    std::string request;
    std::optional<std::string> values[std::size(kJoinFields)];
    std::string_view rest = *query;
    while (!rest.empty()) {
        const std::size_t amp = rest.find('&');
        const std::string_view pair = rest.substr(0, amp);
        rest = amp == std::string_view::npos ? std::string_view() : rest.substr(amp + 1);
        const std::size_t equals = pair.find('=');
        if (equals == std::string_view::npos) continue;
        std::string key = lowered(pair.substr(0, equals));
        const std::string_view value = pair.substr(equals + 1);
        // The private server list sends linkCode= with an access code; an empty field is no field.
        if (value.empty()) continue;
        if (key == "gameinstanceid") key = "gameid";
        if (key == "privateserverlinkcode") key = "linkcode";
        if (key == "request") {
            if (!request.empty()) return std::nullopt;
            request = lowered(value);
            continue;
        }
        for (std::size_t i = 0; i < std::size(kJoinFields); ++i) {
            if (key != kJoinFields[i].launcher_key) continue;
            if (values[i] || !has_shape(value, kJoinFields[i].shape)) return std::nullopt;
            values[i] = std::string(value);
        }
    }

    const auto has = [&](std::string_view key) {
        for (std::size_t i = 0; i < std::size(kJoinFields); ++i) {
            if (kJoinFields[i].launcher_key == key) return values[i].has_value();
        }
        return false;
    };
    const bool place = has("placeid");
    const bool joinable = (request == "requestgame" && place) ||
                          (request == "requestgamejob" && place && has("gameid")) ||
                          (request == "requestprivategame" && place && (has("accesscode") || has("linkcode"))) ||
                          (request == "requestfollowuser" && has("userid"));
    if (!joinable) return std::nullopt;

    std::string out = "roblox://experiences/start";
    char separator = '?';
    for (std::size_t i = 0; i < std::size(kJoinFields); ++i) {
        if (!values[i]) continue;
        out += separator;
        out += kJoinFields[i].deeplink_key;
        out += '=';
        out += *values[i];
        separator = '&';
    }
    return out;
}

bool is_essential_resource(std::string_view uri) {
    if (classify_navigation(uri) == PageAccess::kBlocked) return false;
    const std::optional<Url> url = parse_url(uri);
    const std::string host = host_of(*url);
    if (host == "css.rbxcdn.com" || host == "js.rbxcdn.com") return true;
    if (host == "apis.rbxcdn.com") return url->path == "/captcha/v1/metadata";
    if (host == "arkoselabs.roblox.com") return url->path.starts_with("/v2/") || url->path.starts_with("/fc/");
    return false;
}

bool http_error_hides_page(std::string_view uri) {
    if (!is_essential_resource(uri)) return false;
    const std::optional<Url> url = parse_url(uri);
    return !(host_of(*url) == "arkoselabs.roblox.com" && url->path.starts_with("/fc/"));
}

bool retries_interrupted_resource(std::string_view uri) {
    if (!is_essential_resource(uri)) return false;
    const std::string_view path = parse_url(uri)->path;
    return path.ends_with(".js") || path.ends_with(".css") || path.ends_with("/captcha/v1/metadata");
}

bool is_challenge_page(std::string_view uri) {
    if (classify_navigation(uri) != PageAccess::kPrivileged) return false;
    const std::optional<Url> url = parse_url(uri);
    return host_of(*url) == "www.roblox.com" && url->path.starts_with("/challenge/");
}

std::string log_token(std::string_view text, std::string_view fallback) {
    if (text.empty()) text = fallback;
    std::string out;
    for (char c : text.substr(0, kMaxLogTokenBytes)) {
        const auto byte = static_cast<unsigned char>(c);
        out.push_back(byte >= 0x21 && byte <= 0x7E ? c : '?');
    }
    return out;
}

std::string log_path(std::string_view uri) {
    const std::optional<Url> url = parse_url(uri);
    if (!url) return "none";
    return url->path.empty() ? "/" : log_token(url->path);
}

std::string log_url(std::string_view uri) {
    const std::optional<Url> url = parse_url(uri);
    if (!url) return "scheme=none host=none path=none";
    return "scheme=" + log_token(url->scheme) + " host=" + log_token(url->host.value_or("")) + " path=" + log_path(uri);
}

}
