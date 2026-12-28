// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/instance/launch_link.h"

#include <array>

namespace nightcap::instance {
namespace {

constexpr std::string_view kRedacted = "[redacted]";
constexpr std::array<std::string_view, 2> kLaunchPrefixes = {"roblox-player:", "roblox:"};
struct RedactedPrefix {
    std::string_view text;
    bool inside_json_string;
};
constexpr std::string_view kStudioSignInPrefix = "roblox-studio-auth:";
constexpr std::array<RedactedPrefix, 5> kRedactedPrefixes = {
    {{"roblox-player:", false},
     {"roblox:", false},
     {kStudioSignInPrefix, false},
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

bool opens_in_studio(std::string_view text) { return is_roblox_place_path(text) || is_studio_sign_in_link(text); }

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
