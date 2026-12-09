// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Custom sky: with a custom sky in the asset overlay, every game shows it, games that set
// their own sky included.

#include <algorithm>
#include <array>
#include <atomic>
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

#include "patches/patches.h"

namespace nightcap::run {
namespace {

constexpr std::array<std::string_view, 6> kSkyFaces = {"bk", "dn", "ft", "lf", "rt", "up"};
constexpr std::string_view kSkyName = "Sky.Skybox";

// The face loads' wrapper: it hands its arguments on, with the texture slot
// manager + 0x260 + 16 * index, and returns `out`. Unchanged in 0.746 to 0.749.
constexpr std::int16_t kSkyLoad[] = {0x55, 0x48, 0x89, 0xe5, 0x53, 0x50, 0x48, 0x89, 0xfb, 0x89, 0xc8, 0x48, 0xc1, 0xe0,
                                     0x04, 0x48, 0x8d, 0x0c, 0x06, 0x48, 0x81, 0xc1, X,    X,    X,    X,    0x0f, 0xb6,
                                     0x45, 0x18, 0x50, 0xff, 0x75, 0x10, 0xe8, X,    X,    X,    X,    0x48, 0x83, 0xc4,
                                     0x10, 0x48, 0x89, 0xd8, 0x48, 0x83, 0xc4, 0x08, 0x5b, 0x5d, 0xc3};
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
        if (name[kSkyName.size()] == kSkyFaces[face][0] - 'a' + 'A' &&
            name[kSkyName.size() + 1] == kSkyFaces[face][1]) {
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
        const auto* hit =
            static_cast<const unsigned char*>(memmem(strings.data(), strings.size(), name.c_str(), name.size() + 1));
        if (hit == nullptr) return nullptr;
        names.push_back(hit);
    }
    unsigned char* load = nullptr;
    std::size_t callers = 0;
    bool refused = false;
    for_each_rip_lea(text, [&](std::size_t at, const unsigned char* target) {
        if (std::find(names.begin(), names.end(), target) == names.end()) return true;
        const std::size_t end = std::min(text.size() - 5, at + 1 + kMaxSkyCallDistance);
        for (std::size_t call = at + 7; call < end; ++call) {
            if (text[call] != 0xe8) continue;
            unsigned char* callee = inside(text, rel32_target(&text[call], 1, 5), std::size(kSkyLoad));
            if (callee == nullptr || !matches(kSkyLoad, callee)) continue;
            if (load != nullptr && load != callee) {
                refused = true;
                return false;
            }
            load = callee;
            ++callers;
            break;
        }
        return true;
    });
    return !refused && callers >= kMinSkyCallers ? load : nullptr;
}

void install_sky_hook(std::uintptr_t header_address) {
    PatchLog log("custom sky");
    unsigned char* load = locate_sky_load(text_section(header_address), text_section(header_address, "__cstring"));
    log.searched();
    if (load == nullptr) return log.skipped();
    g_sky_slots = read_at<std::uint32_t>(load + kSkySlotsAt);
    g_sky_inner = reinterpret_cast<SkyInner>(rel32_target(load + kSkyCallAt, 1, 5));
    for (std::size_t face = 0; face < kSkyFaces.size(); ++face) {
        g_sky_ids[face] = "rbxasset://textures/sky/sky512_" + std::string(kSkyFaces[face]) + ".tex";
        GuestContent& content = g_sky_content[face];
        // The low bit marks the long form; Roblox never frees or grows this one.
        content.capacity = (g_sky_ids[face].size() + 1) | 1;
        content.size = g_sky_ids[face].size();
        content.data = g_sky_ids[face].c_str();
    }
    log.jump(load, reinterpret_cast<const void*>(&sky_load));
}

}
