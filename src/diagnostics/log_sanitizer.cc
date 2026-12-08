// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/diagnostics/log_sanitizer.h"

#include <array>

namespace nightcap::diagnostics {
namespace {

constexpr std::array<std::string_view, 7> kSecretMarkers = {
    ".ROBLOSECURITY", "Authorization:", "authenticationTicket", "roblox-player:", "gameinfo:", "http://", "https://"};

constexpr std::array<std::string_view, 19> kKeptMarkers = {
    "[FATAL]",
    "[window]",
    "[vulkan]",
    "[metal]",
    "[input]",
    "[perf]",
    "[native-updater]",
    "[nightcap] version=",
    "[nightcap] patch ",
    "[nightcap] AppKit:",
    " unbound imports",
    "nightcap objc:",
    "nightcap:",
    "  rip 0x",
    "  frame 0x",
    "  stack 0x",
    "Segmentation fault",
    "core dumped",
    "[vr]"};

bool contains_any(std::string_view line, auto markers) {
    for (const std::string_view marker : markers) {
        if (line.find(marker) != std::string_view::npos) return true;
    }
    return false;
}

bool ascii_alnum(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }

bool path_continues(char c) { return ascii_alnum(c) || c == '.' || c == '_' || c == '-' || c == '+' || c == '@'; }

std::string_view utf8_cut(std::string_view text, std::size_t max_bytes) {
    if (text.size() <= max_bytes) return text;
    std::size_t cut = max_bytes;
    while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) --cut;
    return text.substr(0, cut);
}

}

bool IsDiagnosticToken(std::string_view text) {
    if (text.empty() || text.size() > 64 || !ascii_alnum(text.front())) return false;
    for (const char c : text) {
        if (!ascii_alnum(c) && c != '.' && c != '_' && c != ':' && c != '+' && c != '-') return false;
    }
    return true;
}

std::string RedactHome(std::string_view line, std::string_view home) {
    while (home.size() > 1 && home.back() == '/') home.remove_suffix(1);
    if (home.size() <= 1) return std::string(line);
    std::string result;
    std::size_t from = 0;
    for (;;) {
        const std::size_t found = line.find(home, from);
        if (found == std::string_view::npos) break;
        const std::size_t after = found + home.size();
        const bool boundary = after == line.size() || !path_continues(line[after]);
        result.append(line.substr(from, found - from));
        result.append(boundary ? std::string_view("~") : home);
        from = after;
    }
    result.append(line.substr(from));
    return result;
}

std::string SanitizeSupportLog(std::string_view tail, std::string_view home) {
    std::string kept;
    while (!tail.empty()) {
        const std::size_t newline = tail.find('\n');
        const std::string_view line = tail.substr(0, newline);
        tail.remove_prefix(newline == std::string_view::npos ? tail.size() : newline + 1);
        if (contains_any(line, kSecretMarkers) || !contains_any(line, kKeptMarkers)) continue;
        kept += utf8_cut(RedactHome(line, home), kMaximumKeptLineBytes);
        kept += '\n';
    }
    return kept;
}

}
