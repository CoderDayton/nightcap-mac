// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Built-in textures: the client swaps some of its built-in textures for copies it downloads from
// Roblox. For files a texture pack in the asset overlay replaces, this skips the swap so the pack shows.

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <iterator>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "patches/patches.h"

namespace nightcap::run {
namespace {

using LegacyInsert = void (*)(std::uintptr_t table, const char* name, std::size_t size, const char* id,
                              std::size_t id_size);
LegacyInsert g_legacy_insert = nullptr;

constexpr std::string_view kLegacyTableName = "LegacyContentTableMx";
constexpr std::string_view kAssetScheme = "rbxasset://";
constexpr std::string_view kAssetIdScheme = "rbxassetid://";
constexpr unsigned char kLegacyInsertPrologue[] = {0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56,
                                                   0x41, 0x54, 0x53, 0x48, 0x83, 0xec, 0x60, 0x4d,
                                                   0x89, 0xc6, 0x49, 0x89, 0xcf, 0x48, 0x89, 0xfb};
constexpr std::size_t kLegacyReplayed = 15;
constexpr std::int16_t kLegacyInsertCall[] = {0x48, 0x8d, 0x35, X,    X,    X,    X,    0x48, 0x8d, 0x0d, X,
                                              X,    X,    X,    0xba, X,    X,    X,    X,    0x41, 0xb8, X,
                                              X,    X,    X,    0x48, 0x89, 0xdf, 0xe8, X,    X,    X,    X};
constexpr std::size_t kLegacyCallAt = 28;
constexpr std::size_t kLegacyScan = 0x10000;
constexpr std::size_t kMinLegacyEntries = 100;
constexpr std::size_t kLongestLegacyName = 512;

std::vector<const char*>& g_legacy_skipped_names = *new std::vector<const char*>;
std::atomic<std::size_t> g_legacy_skips{0};

void legacy_insert(std::uintptr_t table, const char* name, std::size_t size, const char* id, std::size_t id_size) {
    if (name != nullptr && std::binary_search(g_legacy_skipped_names.begin(), g_legacy_skipped_names.end(), name)) {
        const std::size_t skips = g_legacy_skips.fetch_add(1, std::memory_order_relaxed) + 1;
        std::fprintf(stderr, "[nightcap] legacy texture %.*s comes from the asset overlay (%zu of %zu)\n",
                     static_cast<int>(size), name, skips, g_legacy_skipped_names.size());
        return;
    }
    g_legacy_insert(table, name, size, id, id_size);
}

}

std::optional<LegacyContentTable> locate_legacy_content_table(std::span<unsigned char> text,
                                                              std::span<unsigned char> strings) {
    const unsigned char* table_name = unique_string(strings, kLegacyTableName);
    if (table_name == nullptr) return std::nullopt;
    const std::optional<std::size_t> anchor =
        unique_lea(text, [&](std::size_t at, const unsigned char* target) -> std::optional<std::size_t> {
            if (target != table_name || std::memcmp(&text[at], kLeaRsi, sizeof kLeaRsi) != 0) return std::nullopt;
            return at;
        });
    if (!anchor) return std::nullopt;

    const unsigned char* const strings_end = strings.data() + strings.size();
    LegacyContentTable table;
    const std::size_t end = std::min(text.size(), *anchor + kLegacyScan);
    for (std::size_t at = *anchor; at + std::size(kLegacyInsertCall) <= end; ++at) {
        unsigned char* site = text.data() + at;
        if (site[0] != 0x48 || !matches(kLegacyInsertCall, site)) continue;
        unsigned char* insert = inside(text, rel32_target(site + kLegacyCallAt, 1, 5), sizeof kLegacyInsertPrologue);
        if (insert == nullptr) continue;
        if (table.insert == nullptr) {
            if (std::memcmp(insert, kLegacyInsertPrologue, sizeof kLegacyInsertPrologue) != 0) return std::nullopt;
            table.insert = insert;
        } else if (insert != table.insert) {
            continue;
        }
        const unsigned char* name = rel32_target(site, 3, 7);
        const auto size = read_at<std::uint32_t>(site + 15);
        if (name < strings.data() || size == 0 || size > kLongestLegacyName || name + size >= strings_end ||
            name[size] != 0) {
            return std::nullopt;
        }
        const std::string_view text_name(reinterpret_cast<const char*>(name), size);
        if (text_name.find('\0') != std::string_view::npos ||
            (!text_name.starts_with(kAssetScheme) && !text_name.starts_with(kAssetIdScheme))) {
            return std::nullopt;
        }
        table.names.push_back(text_name);
        at += std::size(kLegacyInsertCall) - 1;
    }
    if (table.names.size() < kMinLegacyEntries) return std::nullopt;
    return table;
}

void install_legacy_content_hook(std::uintptr_t header_address,
                                 const std::function<bool(std::string_view content_path)>& overlaid) {
    PatchLog log("overlaid legacy textures");
    const std::optional<LegacyContentTable> table =
        locate_legacy_content_table(text_section(header_address), text_section(header_address, "__cstring"));
    const double ms = log.searched();
    if (!table) return log.skipped("overlay files for classic textures will not show");
    std::vector<const char*> skipped;
    for (const std::string_view name : table->names) {
        if (!name.starts_with(kAssetScheme)) continue;
        const std::string_view path = name.substr(kAssetScheme.size());
        if (path.empty() || path.front() == '/' || path.find("..") != std::string_view::npos ||
            path.find('\\') != std::string_view::npos) {
            log.say(": ignored the unexpected name %.*s", static_cast<int>(name.size()), name.data());
            continue;
        }
        if (overlaid(path)) skipped.push_back(name.data());
    }
    const double checked_ms = log.since_search();
    if (skipped.empty()) {
        return log.say(" not needed: the overlay replaces none of %zu (%.1f ms, %.1f ms checking files)",
                       table->names.size(), ms, checked_ms);
    }
    std::sort(skipped.begin(), skipped.end());
    skipped.erase(std::unique(skipped.begin(), skipped.end()), skipped.end());
    g_legacy_skipped_names = std::move(skipped);
    g_legacy_insert = reinterpret_cast<LegacyInsert>(replay_prologue(table->insert, kLegacyReplayed));
    if (g_legacy_insert == nullptr) return log.say(" failed: no memory for its trampoline");
    char detail[128];
    std::snprintf(detail, sizeof detail, ": %zu of %zu names come from the overlay (%.1f ms checking files)",
                  g_legacy_skipped_names.size(), table->names.size(), checked_ms);
    log.jump(table->insert, reinterpret_cast<const void*>(&legacy_insert), detail);
}

}
