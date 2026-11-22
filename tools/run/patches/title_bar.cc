// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <span>
#include <string_view>

#include "patches.h"
#include "pattern.h"

namespace nightcap::run {
namespace {

constexpr std::int16_t X = kAnyByte;

constexpr std::int16_t kFeatureRegistration[] = {0x48, 0x8d, 0x35, X, X, X, X, 0x48, 0x8d, 0x0d, X, X, X, X, 0xba};
constexpr std::int16_t kFlagGetter[] = {0x55, 0x48, 0x89, 0xe5, 0x8a, 0x05, X, X, X, X, 0x5d, 0xc3};
constexpr std::string_view kCustomTitleBar = "CustomTitleBarM1Enabled";

bool feature_off() { return false; }

}

unsigned char* locate_engine_feature(std::span<unsigned char> text, std::span<unsigned char> strings,
                                     std::string_view name) {
  const auto* strings_end = strings.data() + strings.size();
  const std::size_t size = std::size(kFeatureRegistration) + 4;
  unsigned char* getter = nullptr;
  constexpr unsigned char kLeaName[] = {0x48, 0x8d, 0x35};
  for (std::size_t at = 0; at + size <= text.size(); ++at) {
    auto* site = static_cast<unsigned char*>(memmem(text.data() + at, text.size() - at, kLeaName, sizeof kLeaName));
    if (site == nullptr) break;
    at = static_cast<std::size_t>(site - text.data());
    if (at + size > text.size()) break;
    if (!matches(kFeatureRegistration, site)) continue;
    std::uint32_t length = 0;
    std::memcpy(&length, site + std::size(kFeatureRegistration), sizeof length);
    if (length != name.size()) continue;
    std::int32_t displacement = 0;
    std::memcpy(&displacement, site + 3, sizeof displacement);
    const unsigned char* text_name = site + 7 + displacement;
    if (text_name < strings.data() || text_name + name.size() >= strings_end ||
        std::memcmp(text_name, name.data(), name.size()) != 0 || text_name[name.size()] != 0) {
      continue;
    }
    std::memcpy(&displacement, site + 10, sizeof displacement);
    const std::ptrdiff_t target = static_cast<std::ptrdiff_t>(at) + 14 + displacement;
    if (target < 0 || static_cast<std::size_t>(target) + std::size(kFlagGetter) > text.size() ||
        !matches(kFlagGetter, text.data() + target) || getter != nullptr) {
      return nullptr;
    }
    getter = text.data() + target;
  }
  return getter;
}

void install_title_bar_patch(std::uintptr_t header_address) {
  const auto started = std::chrono::steady_clock::now();
  unsigned char* getter = locate_engine_feature(text_section(header_address), text_section(header_address, "__cstring"),
                                                kCustomTitleBar);
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
  if (getter == nullptr) {
    std::fprintf(stderr, "[nightcap] patch 'desktop title bar' skipped: client code differs (%.1f ms)\n", ms);
    return;
  }
  const auto code = jump_to(reinterpret_cast<const void*>(&feature_off));
  std::fprintf(stderr, "[nightcap] patch 'desktop title bar' %s\n", write_code(getter, code) ? "applied" : "failed");
  std::fprintf(stderr, "[nightcap] patch 'desktop title bar' located at %p in %.1f ms\n", static_cast<void*>(getter), ms);
}

}
