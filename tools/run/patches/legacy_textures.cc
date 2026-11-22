// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <atomic>
#include <chrono>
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

#include "patches.h"
#include "pattern.h"

extern "C" {
__attribute__((visibility("hidden"))) void* nightcap_legacy_resume = nullptr;
void nightcap_legacy_original(std::uintptr_t table, const char* name, std::size_t size, const char* id,
                              std::size_t id_size);
}

asm(R"(
  .text
  .p2align 4
  .globl nightcap_legacy_original
  .hidden nightcap_legacy_original
  .type nightcap_legacy_original, @function
nightcap_legacy_original:
  pushq %rbp
  movq %rsp, %rbp
  pushq %r15
  pushq %r14
  pushq %r12
  pushq %rbx
  subq $0x60, %rsp
  jmpq *nightcap_legacy_resume(%rip)
  .size nightcap_legacy_original, . - nightcap_legacy_original
)");

namespace nightcap::run {
namespace {

constexpr std::int16_t X = kAnyByte;

constexpr std::string_view kLegacyTableName = "LegacyContentTableMx";
constexpr std::string_view kAssetScheme = "rbxasset://";
constexpr std::string_view kAssetIdScheme = "rbxassetid://";
constexpr unsigned char kLegacyInsertPrologue[] = {0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56,
                                                   0x41, 0x54, 0x53, 0x48, 0x83, 0xec, 0x60, 0x4d,
                                                   0x89, 0xc6, 0x49, 0x89, 0xcf, 0x48, 0x89, 0xfb};
constexpr std::size_t kLegacyReplayed = 15;
constexpr std::int16_t kLegacyInsertCall[] = {0x48, 0x8d, 0x35, X, X, X, X, 0x48, 0x8d, 0x0d, X, X, X, X, 0xba, X, X,
                                              X,    X,    0x41, 0xb8, X, X, X, X, 0x48, 0x89, 0xdf, 0xe8, X, X, X, X};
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
  nightcap_legacy_original(table, name, size, id, id_size);
}

}

std::optional<LegacyContentTable> locate_legacy_content_table(std::span<unsigned char> text,
                                                              std::span<unsigned char> strings) {
  const unsigned char* table_name = unique_string(strings, kLegacyTableName);
  if (table_name == nullptr) return std::nullopt;
  std::optional<std::size_t> anchor;
  constexpr unsigned char kLeaName[] = {0x48, 0x8d, 0x35};
  for (std::size_t at = 0; at + 7 <= text.size(); ++at) {
    const auto* site = static_cast<unsigned char*>(memmem(text.data() + at, text.size() - at, kLeaName, sizeof kLeaName));
    if (site == nullptr) break;
    at = static_cast<std::size_t>(site - text.data());
    if (at + 7 > text.size()) break;
    std::int32_t displacement = 0;
    std::memcpy(&displacement, site + 3, sizeof displacement);
    if (site + 7 + displacement != table_name) continue;
    if (anchor) return std::nullopt;
    anchor = at;
  }
  if (!anchor) return std::nullopt;

  const unsigned char* const strings_end = strings.data() + strings.size();
  LegacyContentTable table;
  const std::size_t end = std::min(text.size(), *anchor + kLegacyScan);
  for (std::size_t at = *anchor; at + std::size(kLegacyInsertCall) <= end; ++at) {
    unsigned char* site = text.data() + at;
    if (site[0] != 0x48 || !matches(kLegacyInsertCall, site)) continue;
    std::int32_t displacement = 0;
    std::memcpy(&displacement, site + kLegacyCallAt + 1, sizeof displacement);
    const std::ptrdiff_t target = static_cast<std::ptrdiff_t>(at + kLegacyCallAt + 5) + displacement;
    if (target < 0 || static_cast<std::size_t>(target) + sizeof kLegacyInsertPrologue > text.size()) continue;
    unsigned char* insert = text.data() + target;
    if (table.insert == nullptr) {
      if (std::memcmp(insert, kLegacyInsertPrologue, sizeof kLegacyInsertPrologue) != 0) return std::nullopt;
      table.insert = insert;
    } else if (insert != table.insert) {
      continue;
    }
    std::memcpy(&displacement, site + 3, sizeof displacement);
    const unsigned char* name = site + 7 + displacement;
    std::uint32_t size = 0;
    std::memcpy(&size, site + 15, sizeof size);
    if (name < strings.data() || size == 0 || size > kLongestLegacyName || name + size >= strings_end || name[size] != 0) {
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
  constexpr const char* kName = "overlaid legacy textures";
  const auto started = std::chrono::steady_clock::now();
  const std::optional<LegacyContentTable> table =
      locate_legacy_content_table(text_section(header_address), text_section(header_address, "__cstring"));
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
  if (!table) {
    std::fprintf(stderr,
                 "[nightcap] patch '%s' skipped: client code differs (%.1f ms); overlay files for classic textures "
                 "will not show\n",
                 kName, ms);
    return;
  }
  std::vector<const char*> skipped;
  for (const std::string_view name : table->names) {
    if (!name.starts_with(kAssetScheme)) continue;
    const std::string_view path = name.substr(kAssetScheme.size());
    if (path.empty() || path.front() == '/' || path.find("..") != std::string_view::npos ||
        path.find('\\') != std::string_view::npos) {
      std::fprintf(stderr, "[nightcap] patch '%s': ignored the unexpected name %.*s\n", kName,
                   static_cast<int>(name.size()), name.data());
      continue;
    }
    if (overlaid(path)) skipped.push_back(name.data());
  }
  const double checked_ms =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count() - ms;
  if (skipped.empty()) {
    std::fprintf(stderr, "[nightcap] patch '%s' not needed: the overlay replaces none of %zu (%.1f ms, %.1f ms checking files)\n",
                 kName, table->names.size(), ms, checked_ms);
    return;
  }
  std::sort(skipped.begin(), skipped.end());
  skipped.erase(std::unique(skipped.begin(), skipped.end()), skipped.end());
  g_legacy_skipped_names = std::move(skipped);
  nightcap_legacy_resume = table->insert + kLegacyReplayed;
  const auto code = jump_to(reinterpret_cast<const void*>(&legacy_insert));
  const bool written = write_code(table->insert, code);
  std::fprintf(stderr, "[nightcap] patch '%s' %s: %zu of %zu names come from the overlay (%.1f ms checking files)\n",
               kName, written ? "applied" : "failed", g_legacy_skipped_names.size(), table->names.size(), checked_ms);
  std::fprintf(stderr, "[nightcap] patch '%s' located at %p in %.1f ms\n", kName, static_cast<void*>(table->insert),
               ms);
}

}
