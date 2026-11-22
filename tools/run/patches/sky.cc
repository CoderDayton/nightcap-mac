// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "patches.h"
#include "pattern.h"

namespace nightcap::run {
namespace {

constexpr std::int16_t X = kAnyByte;

constexpr std::array<std::string_view, 6> kSkyFaces = {"bk", "dn", "ft", "lf", "rt", "up"};
constexpr std::string_view kSkyName = "Sky.Skybox";

// The face loads' wrapper: it hands its arguments on, with the texture slot
// manager + 0x260 + 16 * index, and returns `out`. Unchanged in 0.746 and 0.747.
constexpr std::int16_t kSkyLoad[] = {0x55, 0x48, 0x89, 0xe5, 0x53, 0x50, 0x48, 0x89, 0xfb, 0x89, 0xc8, 0x48, 0xc1,
                                     0xe0, 0x04, 0x48, 0x8d, 0x0c, 0x06, 0x48, 0x81, 0xc1, X,    X,    X,    X,
                                     0x0f, 0xb6, 0x45, 0x18, 0x50, 0xff, 0x75, 0x10, 0xe8, X,    X,    X,    X,
                                     0x48, 0x83, 0xc4, 0x10, 0x48, 0x89, 0xd8, 0x48, 0x83, 0xc4, 0x08, 0x5b, 0x5d, 0xc3};
constexpr std::size_t kSkySlotsAt = 22, kSkyCallAt = 34;
// Twelve in 0.747: six faces in each of the two sky renderers.
constexpr std::size_t kMinSkyCallers = 6;
constexpr std::size_t kMaxSkyCallDistance = 0x80;

using SkyInner = std::uintptr_t (*)(std::uintptr_t out, std::uintptr_t manager, std::uintptr_t content,
                                    std::uintptr_t slot, std::uintptr_t r8, std::uintptr_t r9, float f,
                                    std::uintptr_t debug_name, std::uintptr_t flag);
SkyInner g_sky_inner = nullptr;
std::uint32_t g_sky_slots = 0;

// Roblox's Content: a type, worked out from the ID while it is 0, then a
// libc++ std::string in its long form.
struct GuestContent {
  std::uint64_t type = 0;
  std::uint64_t capacity = 0;
  std::uint64_t size = 0;
  const char* data = nullptr;
};
std::array<std::string, kSkyFaces.size()>& g_sky_ids = *new std::array<std::string, kSkyFaces.size()>;
std::array<GuestContent, kSkyFaces.size()> g_sky_content;
// Hash of the content last logged for each face: one line per sky, not per load.
std::array<std::atomic<std::size_t>, kSkyFaces.size()> g_sky_logged;

std::size_t sky_face(std::string_view name) {
  if (name.size() != kSkyName.size() + 2 || !name.starts_with(kSkyName)) return kSkyFaces.size();
  for (std::size_t face = 0; face < kSkyFaces.size(); ++face) {
    if (name[kSkyName.size()] == kSkyFaces[face][0] - 'a' + 'A' && name[kSkyName.size() + 1] == kSkyFaces[face][1]) {
      return face;
    }
  }
  return kSkyFaces.size();
}

std::uintptr_t sky_load(std::uintptr_t out, std::uintptr_t manager, std::uintptr_t content, std::uintptr_t index,
                        std::uintptr_t r8, std::uintptr_t r9, float f, std::uintptr_t debug_name, std::uintptr_t flag) {
  const std::size_t face = sky_face(guest_string(debug_name));
  if (face < kSkyFaces.size()) {
    const std::string_view replaced = content != 0 ? guest_string(content + 8) : std::string_view();
    const std::size_t hash = std::hash<std::string_view>{}(replaced) | 1;
    if (g_sky_logged[face].exchange(hash) != hash) {
      std::fprintf(stderr, "[nightcap] custom sky face %s drawn in place of %.*s\n", kSkyFaces[face].data(),
                   static_cast<int>(replaced.size()), replaced.data());
    }
    content = reinterpret_cast<std::uintptr_t>(&g_sky_content[face]);
  }
  // The wrapper reads the index as 32 bits and the flag as a byte.
  const std::uintptr_t slot = manager + g_sky_slots + 16 * (index & 0xffffffffu);
  g_sky_inner(out, manager, content, slot, r8, r9, f, debug_name, flag & 0xffu);
  return out;
}

}

unsigned char* locate_sky_load(std::span<unsigned char> text, std::span<unsigned char> strings) {
  std::vector<const unsigned char*> names;
  for (const std::string_view face : kSkyFaces) {
    std::string name = std::string(kSkyName) + static_cast<char>(face[0] - 'a' + 'A') + face[1];
    const auto* hit = static_cast<const unsigned char*>(memmem(strings.data(), strings.size(), name.c_str(), name.size() + 1));
    if (hit == nullptr) return nullptr;
    names.push_back(hit);
  }
  unsigned char* load = nullptr;
  std::size_t callers = 0;
  for (std::size_t at = 1; at + 7 <= text.size(); ++at) {
    const auto* hit = static_cast<unsigned char*>(std::memchr(text.data() + at, 0x8d, text.size() - at - 6));
    if (hit == nullptr) break;
    at = static_cast<std::size_t>(hit - text.data());
    // lea r64, [rip + disp32]
    if ((hit[-1] & 0xfb) != 0x48 || (hit[1] & 0xc7) != 0x05) continue;
    std::int32_t displacement = 0;
    std::memcpy(&displacement, hit + 2, sizeof displacement);
    if (std::find(names.begin(), names.end(), hit + 6 + displacement) == names.end()) continue;
    const std::size_t end = std::min(text.size() - 5, at + kMaxSkyCallDistance);
    for (std::size_t call = at + 6; call < end; ++call) {
      if (text[call] != 0xe8) continue;
      std::memcpy(&displacement, &text[call + 1], sizeof displacement);
      const std::ptrdiff_t target = static_cast<std::ptrdiff_t>(call) + 5 + displacement;
      if (target < 0 || static_cast<std::size_t>(target) + std::size(kSkyLoad) > text.size()) continue;
      unsigned char* callee = text.data() + target;
      if (!matches(kSkyLoad, callee)) continue;
      if (load != nullptr && load != callee) return nullptr;
      load = callee;
      ++callers;
      break;
    }
  }
  return callers >= kMinSkyCallers ? load : nullptr;
}

void install_sky_hook(std::uintptr_t header_address) {
  const auto started = std::chrono::steady_clock::now();
  unsigned char* load = locate_sky_load(text_section(header_address), text_section(header_address, "__cstring"));
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
  if (load == nullptr) {
    std::fprintf(stderr, "[nightcap] patch 'custom sky' skipped: client code differs (%.1f ms)\n", ms);
    return;
  }
  std::int32_t displacement = 0;
  std::memcpy(&g_sky_slots, load + kSkySlotsAt, sizeof g_sky_slots);
  std::memcpy(&displacement, load + kSkyCallAt + 1, sizeof displacement);
  g_sky_inner = reinterpret_cast<SkyInner>(load + kSkyCallAt + 5 + displacement);
  for (std::size_t face = 0; face < kSkyFaces.size(); ++face) {
    g_sky_ids[face] = "rbxasset://textures/sky/sky512_" + std::string(kSkyFaces[face]) + ".tex";
    GuestContent& content = g_sky_content[face];
    // The low bit marks the long form; Roblox never frees or grows this one.
    content.capacity = (g_sky_ids[face].size() + 1) | 1;
    content.size = g_sky_ids[face].size();
    content.data = g_sky_ids[face].c_str();
  }
  const auto code = jump_to(reinterpret_cast<const void*>(&sky_load));
  std::fprintf(stderr, "[nightcap] patch 'custom sky' %s\n", write_code(load, code) ? "applied" : "failed");
  std::fprintf(stderr, "[nightcap] patch 'custom sky' located at %p in %.1f ms\n", static_cast<void*>(load), ms);
}

}
