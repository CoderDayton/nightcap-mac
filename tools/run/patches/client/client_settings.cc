// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "patches/patches.h"

namespace nightcap::run {
namespace {

constexpr std::string_view kAllowlistFlag = "AllowedPublicFlags";
constexpr std::size_t kEntrySize = 32, kValueSize = 24, kMostLookups = 8;
constexpr unsigned char kPrologue[] = {0x55, 0x48, 0x89, 0xe5};
// call find; test rax, rax; je +4; mov byte [rax + allowed], 1. Searched by the
// part after the call, which holds no address.
constexpr unsigned char kMarksFound[] = {0x48, 0x85, 0xc0, 0x74, 0x04, 0xc6, 0x40};
constexpr std::size_t kAllowedAfter = sizeof kMarksFound;

// Where the flag named `name` keeps its value: from its one registry entry, or
// up to 0.747 from the code that registers it, lea rdi, name; lea rsi, value.
const unsigned char* flag_value(std::span<unsigned char> text, std::span<unsigned char> table,
                                const unsigned char* name, std::size_t length) {
    const unsigned char* value = nullptr;
    bool twice = false;
    for (std::size_t at = 0; at + kEntrySize <= table.size(); at += 8) {
        if (read_at<std::uintptr_t>(&table[at]) != reinterpret_cast<std::uintptr_t>(name) ||
            read_at<std::uint64_t>(&table[at + 8]) != length) {
            continue;
        }
        twice = value != nullptr;
        value = reinterpret_cast<const unsigned char*>(read_at<std::uintptr_t>(&table[at + 16]));
    }
    if (value != nullptr) return twice ? nullptr : value;
    return unique_lea(text, [&](std::size_t at, const unsigned char* target) -> const unsigned char* {
        if (target != name || at + 2 * kLeaLength > text.size() ||
            std::memcmp(&text[at + kLeaLength], kLeaRsi, sizeof kLeaRsi) != 0) {
            return nullptr;
        }
        return rel32_target(&text[at + kLeaLength], sizeof kLeaRsi, kLeaLength);
    });
}

// From the frame setup at or before `at` to the next one.
std::span<unsigned char> function_around(std::span<unsigned char> text, unsigned char* at) {
    unsigned char* start = at;
    while (start > text.data() && std::memcmp(start, kPrologue, sizeof kPrologue) != 0) --start;
    unsigned char* const end = text.data() + text.size();
    const auto* next = static_cast<unsigned char*>(
        memmem(at + 1, static_cast<std::size_t>(end - at - 1), kPrologue, sizeof kPrologue));
    return {start, next != nullptr ? next : end};
}

// A RIP-relative operand inside the value: disp32 ends the instruction.
bool reads(std::span<const unsigned char> function, const unsigned char* value) {
    const auto wanted = reinterpret_cast<std::intptr_t>(value);
    for (std::size_t at = 0; at + 4 <= function.size(); ++at) {
        const std::intptr_t into =
            reinterpret_cast<std::intptr_t>(&function[at]) + 4 + read_at<std::int32_t>(&function[at]) - wanted;
        if (into >= 0 && into < static_cast<std::intptr_t>(kValueSize)) return true;
    }
    return false;
}

// The client's string views are {data, size}, unlike this library's.
struct GuestView {
    const char* data;
    std::size_t size;
};
using FindFlag = unsigned char* (*)(void* map, const GuestView* name);

FindFlag g_find = nullptr;
std::uint8_t g_allowed_offset = 0;
std::vector<std::string_view> g_names;

unsigned char* find_and_mark(void* map, const GuestView* name) {
    for (const std::string_view own : g_names) {
        const GuestView view{own.data(), own.size()};
        if (unsigned char* entry = g_find(map, &view)) entry[g_allowed_offset] = 1;
    }
    return g_find(map, name);
}

}

std::optional<SettingsLookups> locate_client_settings(std::span<unsigned char> text, std::span<unsigned char> strings,
                                                      std::span<unsigned char> flag_table) {
    const unsigned char* name = unique_string(strings, kAllowlistFlag);
    const unsigned char* value = name != nullptr ? flag_value(text, flag_table, name, kAllowlistFlag.size()) : nullptr;
    if (value == nullptr) return std::nullopt;
    SettingsLookups sites;
    std::span<unsigned char> checked, reader;
    unsigned char* const end = text.data() + text.size();
    for (unsigned char* at = text.data() + kRel32Length;;) {
        auto* hit = static_cast<unsigned char*>(
            memmem(at, static_cast<std::size_t>(end - at), kMarksFound, sizeof kMarksFound));
        if (hit == nullptr || hit + kAllowedAfter + 2 > end) break;
        at = hit + 1;
        unsigned char* call = hit - kRel32Length;
        if (call[0] != kCallRel32 || hit[kAllowedAfter + 1] != 0x01) continue;
        if (checked.empty() || call < checked.data() || call >= checked.data() + checked.size()) {
            checked = function_around(text, call);
            if (!reads(checked, value)) continue;
            if (!reader.empty() && reader.data() != checked.data()) return std::nullopt;
            reader = checked;
        } else if (reader.data() != checked.data()) {
            continue;
        }
        const unsigned char* find = rel32_target(call, 1, kRel32Length);
        const std::uint8_t allowed = hit[kAllowedAfter];
        if (!sites.calls.empty() && (find != sites.find || allowed != sites.allowed_offset)) return std::nullopt;
        if (sites.calls.size() == kMostLookups) return std::nullopt;
        sites.calls.push_back(call);
        sites.find = find;
        sites.allowed_offset = allowed;
    }
    if (sites.calls.empty()) return std::nullopt;
    return sites;
}

bool apply_client_settings(std::uintptr_t header_address, std::span<const std::string_view> names) {
    const std::span<unsigned char> text = text_section(header_address);
    const auto sites = locate_client_settings(text, text_section(header_address, "__cstring"),
                                              image_section(header_address, "__DATA", "__const"));
    if (!sites || inside(text, sites->find, 1) == nullptr) return false;
    const void* stub = jump_near(sites->calls.front(), reinterpret_cast<const void*>(&find_and_mark));
    if (stub == nullptr) return false;
    g_find = reinterpret_cast<FindFlag>(sites->find);
    g_allowed_offset = sites->allowed_offset;
    g_names.assign(names.begin(), names.end());
    for (unsigned char* call : sites->calls) {
        if (!write_rel32(call, kCallRel32, stub)) return false;
    }
    return true;
}

}
