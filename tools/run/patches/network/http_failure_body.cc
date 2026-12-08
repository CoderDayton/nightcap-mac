// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>

#include "patches/patches.h"

namespace nightcap::run {
namespace {

// Roblox's HTTP trace (0.746 to 0.749): void trace(client, response, body
// size, url). It writes the HttpTraceError line with the status and body size
// but never the body.
constexpr std::int16_t kTracePrologue[] = {0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54,
                                           0x53, 0x48, 0x81, 0xec, X,    X,    0x00, 0x00, 0x49, 0x89, 0xce, 0x48,
                                           0x89, 0x95, X,    X,    0xff, 0xff, 0x48, 0x89, 0xf3, 0x48, 0x89, 0xbd,
                                           X,    X,    0xff, 0xff, 0x4c, 0x8b, 0xa6, 0xb0, 0x00, 0x00, 0x00};
// push rbp .. push r12: whole instructions, none of them RIP-relative.
constexpr std::size_t kTraceReplayed = 12;
constexpr std::size_t kFormatReach = 0x800;
constexpr std::string_view kStatusFormat =
    "status:%d %s bodySize:%zu%s%s url:{ %s } ip:%s external:%d numberOfTimesRetried:%d";

// The response: its HTTP status, and its body object, whose virtual size()
// and data() sit in slots 2 and 3.
constexpr std::size_t kStatus = 0x18, kBody = 0x48;
constexpr std::size_t kBodySize = 0x10, kBodyData = 0x18;

constexpr std::size_t kShownBytes = 300;
constexpr std::size_t kRemembered = 256;

using Trace = void (*)(void* client, const unsigned char* response, std::size_t body_size, const unsigned char* url);
Trace g_trace = nullptr;

std::mutex g_seen_lock;
std::unordered_set<std::size_t> g_seen;

// A libc++ std::string: short strings live inline after a size byte.
std::string_view guest_std_string(const unsigned char* string) {
    if (string == nullptr) return {};
    if ((string[0] & 1) == 0)
        return {reinterpret_cast<const char*>(string + 1), static_cast<std::size_t>(string[0] >> 1)};
    return {read_at<const char*>(string + 0x10), read_at<std::size_t>(string + 8)};
}

std::string_view body_of(const unsigned char* response, std::size_t size) {
    const auto* body = read_at<const unsigned char*>(response + kBody);
    if (body == nullptr || size == 0) return {};
    const auto* table = read_at<const unsigned char*>(body);
    const auto data = read_at<const char* (*)(const void*)>(table + kBodyData);
    const auto length = read_at<std::size_t (*)(const void*)>(table + kBodySize);
    const char* bytes = data(body);
    return bytes == nullptr ? std::string_view() : std::string_view(bytes, std::min(length(body), size));
}

void trace_with_body(void* client, const unsigned char* response, std::size_t body_size, const unsigned char* url) {
    g_trace(client, response, body_size, url);
    const int status = read_at<int>(response + kStatus);
    if (status < 400 || status > 599 || body_size == 0) return;
    const std::string_view link = guest_std_string(url);
    const std::string_view body = body_of(response, body_size);
    const std::optional<std::string> line = http_failure_line(status, link, body);
    if (!line) return;
    {
        const std::lock_guard guard(g_seen_lock);
        if (g_seen.size() >= kRemembered || !g_seen.insert(std::hash<std::string>{}(*line)).second) return;
    }
    std::fprintf(stderr, "%s\n", line->c_str());
}

bool sensitive(std::string_view body) {
    const auto same = [](char a, char b) { return (a >= 'A' && a <= 'Z' ? a + ('a' - 'A') : a) == b; };
    for (const std::string_view marker : {"roblosecurity", "ticket", "token", "authorization", "cookie"}) {
        if (std::search(body.begin(), body.end(), marker.begin(), marker.end(), same) != body.end()) return true;
    }
    return false;
}

}  // namespace

std::optional<std::string> http_failure_line(int status, std::string_view url, std::string_view body) {
    if (body.empty()) return std::nullopt;
    // The host and path; a query can carry ids or keys.
    if (const std::size_t scheme = url.find("://"); scheme != std::string_view::npos) url.remove_prefix(scheme + 3);
    url = url.substr(0, url.find_first_of("?#"));
    std::string line = "[nightcap] HTTP " + std::to_string(status) + " from " + std::string(url) + ": ";
    if (sensitive(body)) return line + "(body withheld: it may hold a sign-in secret)";
    for (const char c : body.substr(0, kShownBytes)) {
        if (c == '\n' || c == '\r' || c == '\t') {
            line += ' ';
        } else if (static_cast<unsigned char>(c) < 0x20 || static_cast<unsigned char>(c) > 0x7e) {
            char escaped[5];
            std::snprintf(escaped, sizeof escaped, "\\x%02x", static_cast<unsigned char>(c));
            line += escaped;
        } else {
            line += c;
        }
    }
    if (body.size() > kShownBytes) line += "...";
    return line;
}

unsigned char* locate_http_trace(std::span<unsigned char> text, std::span<unsigned char> strings) {
    const unsigned char* format = unique_string(strings, kStatusFormat);
    if (format == nullptr) return nullptr;
    unsigned char* found = nullptr;
    bool twice = false;
    for_each_rip_lea(text, [&](std::size_t at, const unsigned char* target) {
        if (target != format) return true;
        for (std::size_t back = 0; back < kFormatReach && back <= at; ++back) {
            if (at - back + std::size(kTracePrologue) > text.size()) continue;
            if (matches(kTracePrologue, text.data() + at - back)) {
                twice = found != nullptr && found != text.data() + at - back;
                found = text.data() + at - back;
                break;
            }
        }
        return !twice;
    });
    return twice ? nullptr : found;
}

void install_http_failure_body(std::uintptr_t header_address) {
    PatchLog log("http failure body");
    unsigned char* const trace =
        locate_http_trace(text_section(header_address), text_section(header_address, "__cstring"));
    log.searched();
    if (trace == nullptr) return log.skipped("; failed web requests log no body");
    g_trace = reinterpret_cast<Trace>(replay_prologue(trace, kTraceReplayed));
    if (g_trace == nullptr) return log.skipped("; failed web requests log no body");
    log.jump(trace, reinterpret_cast<const void*>(&trace_with_body));
}

}  // namespace nightcap::run
