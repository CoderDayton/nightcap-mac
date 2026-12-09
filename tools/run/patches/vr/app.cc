// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// VR app: tells the client's scripts it's a VR build while a headset is on, so they show
// Roblox's VR menus and controls.

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "patches/patches.h"

namespace nightcap::run {
namespace {

// lea rsi, function; lea rcx, name: the middle of IsVRAppBuild's registration
// up to 0.748. From 0.749, lea rdx, name; then, after the descriptor is built,
// lea rax, function; mov [descriptor + 0xa8], rax.
constexpr unsigned char kStoreRax[] = {0x48, 0x89, 0x05};
constexpr std::size_t kStoreWithin = 0x40;
constexpr unsigned char kReturnsFalse[] = {0x55, 0x48, 0x89, 0xe5, 0x31, 0xc0, 0x5d, 0xc3};

bool (*g_in_headset)() = nullptr;

// While false, the client's scripts keep the flat app's VR menus: they bunch up
// and a click moves the player.
bool vr_app_build(const void*) { return g_in_headset(); }

const unsigned char* registered_function(std::span<unsigned char> text, std::size_t name_lea) {
    const unsigned char* lea = &text[name_lea];
    if (std::memcmp(lea, kLeaRcx, sizeof kLeaRcx) == 0) {
        if (name_lea < kLeaLength || std::memcmp(lea - kLeaLength, kLeaRsi, sizeof kLeaRsi) != 0) return nullptr;
        return rel32_target(lea - kLeaLength, sizeof kLeaRsi, kLeaLength);
    }
    if (std::memcmp(lea, kLeaRdx, sizeof kLeaRdx) != 0) return nullptr;
    const std::size_t end = std::min(text.size(), name_lea + kStoreWithin);
    for (std::size_t at = name_lea + kLeaLength; at + 2 * kLeaLength <= end; ++at) {
        if (std::memcmp(&text[at], kLeaRax, sizeof kLeaRax) == 0 &&
            std::memcmp(&text[at + kLeaLength], kStoreRax, sizeof kStoreRax) == 0) {
            return rel32_target(&text[at], sizeof kLeaRax, kLeaLength);
        }
    }
    return nullptr;
}

}  // namespace

const unsigned char* locate_vr_app_build(std::span<unsigned char> text, const unsigned char* name) {
    return unique_lea(text, [&](std::size_t at, const unsigned char* target) -> const unsigned char* {
        const unsigned char* function = target == name ? registered_function(text, at) : nullptr;
        if (inside(text, function, sizeof kReturnsFalse) == nullptr ||
            std::memcmp(function, kReturnsFalse, sizeof kReturnsFalse) != 0) {
            return nullptr;
        }
        return function;
    });
}

// The function is 8 bytes, too short for an absolute jump: a rel32 jump goes
// to one placed nearby.
void install_vr_app_build(std::uintptr_t header_address, bool (*in_headset)()) {
    PatchLog log("VR app build");
    std::span<unsigned char> text = text_section(header_address);
    const unsigned char* name = unique_string(text_section(header_address, "__cstring"), "IsVRAppBuild");
    unsigned char* function =
        inside(text, name != nullptr ? locate_vr_app_build(text, name) : nullptr, sizeof kReturnsFalse);
    log.searched();
    if (function == nullptr) {
        log.skipped("the flat app's VR menus stay");
        return;
    }
    g_in_headset = in_headset;
    const void* stub = jump_near(function, reinterpret_cast<const void*>(&vr_app_build));
    if (stub == nullptr) return log.failed("no memory within reach of the function; the flat app's VR menus stay");
    if (!write_rel32(function, kJmpRel32, stub))
        return log.failed("couldn't write the jump; the flat app's VR menus stay");
    log.say(" applied: the client's scripts run its VR app (%.1f ms)", log.searched());
}

}
