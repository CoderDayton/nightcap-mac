// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/instance/launch_link.h"

#include <array>
#include <charconv>
#include <cstdint>
#include <format>

namespace nightcap::instance {
namespace {

constexpr std::string_view kRedacted = "[redacted]";
constexpr std::array<std::string_view, 2> kLaunchPrefixes = {"roblox-player:", "roblox:"};
struct RedactedPrefix {
    std::string_view text;
    bool inside_json_string;
};
constexpr std::string_view kStudioSignInPrefix = "roblox-studio-auth:";
constexpr std::string_view kStudioEditPrefix = "roblox-studio:";
constexpr std::array<RedactedPrefix, 6> kRedactedPrefixes = {
    {{"roblox-player:", false},
     {"roblox:", false},
     {kStudioSignInPrefix, false},
     {kStudioEditPrefix, false},
     {"gameinfo:", false},
     {"ticket=", true}}};

char lower(char byte) { return byte >= 'A' && byte <= 'Z' ? static_cast<char>(byte - 'A' + 'a') : byte; }

bool alphanumeric(char byte) {
    return (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || (byte >= '0' && byte <= '9');
}

bool starts_with_folded(std::string_view text, std::string_view prefix) {
    if (text.size() < prefix.size()) return false;
    for (std::size_t i = 0; i < prefix.size(); ++i) {
        if (lower(text[i]) != prefix[i]) return false;
    }
    return true;
}

bool equals_folded(std::string_view text, std::string_view lowered) {
    return text.size() == lowered.size() && starts_with_folded(text, lowered);
}

std::int64_t positive_id(std::string_view text) {
    std::int64_t id = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), id);
    return error == std::errc{} && end == text.data() + text.size() && id > 0 ? id : 0;
}

bool control(unsigned char byte) { return byte < 0x20 || byte == 0x7f; }

bool has_control(std::string_view text) {
    for (const char byte : text) {
        if (control(static_cast<unsigned char>(byte))) return true;
    }
    return false;
}

bool ends_value(char byte) {
    const auto value = static_cast<unsigned char>(byte);
    return value <= 0x20 || value == 0x7f || byte == '"' || byte == '\'' || byte == '<' || byte == '>' || byte == '`';
}

bool ends_json_string_value(std::string_view text, std::size_t at) {
    const auto value = static_cast<unsigned char>(text[at]);
    return value <= 0x20 || value == 0x7f || (text[at] == '"' && (at == 0 || text[at - 1] != '\\'));
}

int hex_digit(char byte) {
    if (byte >= '0' && byte <= '9') return byte - '0';
    const char letter = lower(byte);
    return letter >= 'a' && letter <= 'f' ? letter - 'a' + 10 : -1;
}

std::string percent_decoded(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        const bool escaped =
            text[i] == '%' && i + 2 < text.size() && hex_digit(text[i + 1]) >= 0 && hex_digit(text[i + 2]) >= 0;
        if (!escaped) {
            out.push_back(text[i]);
            continue;
        }
        out.push_back(static_cast<char>(hex_digit(text[i + 1]) * 16 + hex_digit(text[i + 2])));
        i += 2;
    }
    return out;
}

}

bool is_roblox_launch_link(std::string_view text) {
    if (text.size() > kMaximumLaunchLinkBytes) return false;
    bool prefixed = false;
    for (const std::string_view prefix : kLaunchPrefixes) prefixed = prefixed || starts_with_folded(text, prefix);
    return prefixed && !has_control(text);
}

bool is_studio_sign_in_link(std::string_view text) {
    return text.size() <= kMaximumLaunchLinkBytes && starts_with_folded(text, kStudioSignInPrefix) &&
           !has_control(text);
}

bool is_studio_edit_link(std::string_view text) {
    return text.size() <= kMaximumLaunchLinkBytes && starts_with_folded(text, kStudioEditPrefix) && !has_control(text);
}

std::optional<StudioPlace> studio_edit_place(std::string_view link) {
    if (!is_studio_edit_link(link)) return std::nullopt;
    StudioPlace place;
    std::string_view rest = link.substr(kStudioEditPrefix.size());
    while (!rest.empty()) {
        const std::size_t plus = rest.find('+');
        const std::string_view field = rest.substr(0, plus);
        rest = plus == std::string_view::npos ? std::string_view() : rest.substr(plus + 1);
        const std::size_t colon = field.find(':');
        if (colon == std::string_view::npos) continue;
        const std::string_view key = field.substr(0, colon);
        const std::string_view value = field.substr(colon + 1);
        if (equals_folded(key, "task") && !equals_folded(value, "editplace")) return std::nullopt;
        if (equals_folded(key, "placeid")) place.place_id = positive_id(value);
        if (equals_folded(key, "universeid")) place.universe_id = positive_id(value);
    }
    if (place.place_id == 0 || place.universe_id == 0) return std::nullopt;
    return place;
}

std::string studio_edit_link(const StudioPlace& place) {
    return std::format("{}1+launchmode:edit+task:EditPlace+placeId:{}+universeId:{}", kStudioEditPrefix, place.place_id,
                       place.universe_id);
}

std::string studio_sign_in_key(std::string_view url) {
    if (url.size() > kMaximumLaunchLinkBytes) return {};
    constexpr std::string_view kState = "state=";
    std::size_t at = url.find(kState);
    while (at != std::string_view::npos && (at == 0 || (url[at - 1] != '?' && url[at - 1] != '&'))) {
        at = url.find(kState, at + 1);
    }
    if (at == std::string_view::npos) return {};
    const std::string_view value = url.substr(at + kState.size());
    // FNV-1a over letters and digits: a browser may escape the rest differently on the way back.
    std::uint64_t hash = 0xcbf29ce484222325;
    std::size_t counted = 0;
    for (const char byte : percent_decoded(value.substr(0, value.find_first_of("&#")))) {
        if (!alphanumeric(byte)) continue;
        hash = (hash ^ static_cast<unsigned char>(byte)) * 0x100000001b3;
        ++counted;
    }
    return counted == 0 ? std::string() : std::format("{:09x}", hash >> 28);
}

bool opens_in_studio(std::string_view text) {
    return is_roblox_place_path(text) || is_studio_sign_in_link(text) || studio_edit_place(text).has_value();
}

bool is_roblox_place_path(std::string_view text) {
    if (!text.starts_with('/') || text.size() > kMaximumLaunchLinkBytes) return false;
    if (text.find('\0') != std::string_view::npos) return false;
    const std::string_view name = text.substr(text.rfind('/') + 1);
    const std::size_t dot = name.rfind('.');
    if (dot == std::string_view::npos) return false;
    const std::string_view extension = name.substr(dot);
    return extension.size() <= 6 && (starts_with_folded(extension, ".rbxlx") ||
                                     (extension.size() == 5 && starts_with_folded(extension, ".rbxl")));
}

std::string redact_launch_links(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    std::size_t at = 0;
    while (at < text.size()) {
        const RedactedPrefix* matched_prefix = nullptr;
        if (at == 0 || !alphanumeric(text[at - 1])) {
            for (const RedactedPrefix& prefix : kRedactedPrefixes) {
                if (starts_with_folded(text.substr(at), prefix.text)) {
                    matched_prefix = &prefix;
                    break;
                }
            }
        }
        if (matched_prefix == nullptr) {
            out.push_back(text[at++]);
            continue;
        }
        const std::size_t matched = matched_prefix->text.size();
        std::size_t end = at + matched;
        while (end < text.size() &&
               !(matched_prefix->inside_json_string ? ends_json_string_value(text, end) : ends_value(text[end]))) {
            ++end;
        }
        out.append(text.substr(at, matched));
        if (end > at + matched) out.append(kRedacted);
        at = end;
    }
    return out;
}

}
