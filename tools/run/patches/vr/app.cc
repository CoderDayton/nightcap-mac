// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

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
constexpr unsigned char kLeaRsi[] = {0x48, 0x8d, 0x35}, kLeaRcx[] = {0x48, 0x8d, 0x0d}, kLeaRdx[] = {0x48, 0x8d, 0x15},
                        kLeaRax[] = {0x48, 0x8d, 0x05}, kStoreRax[] = {0x48, 0x89, 0x05};
constexpr std::size_t kLeaLength = 7, kStoreWithin = 0x40;
constexpr unsigned char kReturnsFalse[] = {0x55, 0x48, 0x89, 0xe5, 0x31, 0xc0, 0x5d, 0xc3};
// lea rdi, [rbp+disp8]; call find(map, &name); test rax, rax; je; mov byte [rax+0x10], 1.
constexpr std::int16_t kExtraAllowed[] = {0x48, 0x8d, 0x7d, X,    0xe8, X,    X,    X,    X,    0x48, 0x85,
                                          0xc0, 0x74, 0x04, 0xc6, 0x40, 0x10, 0x01, 0x4c, 0x89, 0xeb};
constexpr std::size_t kExtraAllowedCall = 4, kEntryAllowed = 0x10;

// The client's string views are {data, size}, unlike this library's.
struct GuestView {
    const char* data;
    std::size_t size;
};
using FindFlag = unsigned char* (*)(void* map, const GuestView* name);

FindFlag g_find_flag = nullptr;
std::vector<std::string_view> g_allowed_flags;
bool (*g_in_headset)() = nullptr;

// While false, the client's scripts keep the flat app's VR menus: they bunch up
// and a click moves the player.
bool vr_app_build(const void*) { return g_in_headset(); }

unsigned char* allow_own_flags(void* map, const GuestView* extra) {
    for (const std::string_view name : g_allowed_flags) {
        const GuestView view{name.data(), name.size()};
        if (unsigned char* entry = g_find_flag(map, &view)) entry[kEntryAllowed] = 1;
    }
    return g_find_flag(map, extra);
}

}

namespace {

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
    const unsigned char* found = nullptr;
    bool twice = false;
    for_each_rip_lea(text, [&](std::size_t at, const unsigned char* target) {
        const unsigned char* function = target == name ? registered_function(text, at) : nullptr;
        if (function == nullptr) return true;
        if (inside(text, function, sizeof kReturnsFalse) == nullptr ||
            std::memcmp(function, kReturnsFalse, sizeof kReturnsFalse) != 0) {
            return true;
        }
        twice = found != nullptr;
        found = function;
        return !twice;
    });
    return twice ? nullptr : found;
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
    if (stub == nullptr || !write_rel32(function, kJmpRel32, stub)) log.skipped("the flat app's VR menus stay");
}

std::optional<std::array<unsigned char*, 2>> locate_flag_filter_calls(std::span<unsigned char> text) {
    std::array<unsigned char*, 2> calls{};
    std::size_t count = 0;
    for (std::size_t at = 0; at + std::size(kExtraAllowed) <= text.size(); ++at) {
        if (!matches(kExtraAllowed, text.data() + at)) continue;
        if (count == calls.size()) return std::nullopt;
        calls[count++] = text.data() + at + kExtraAllowedCall;
    }
    if (count != calls.size() || rel32_target(calls[0], 1, kRel32Length) != rel32_target(calls[1], 1, kRel32Length)) {
        return std::nullopt;
    }
    return calls;
}

bool install_flag_allowance(std::uintptr_t header_address, std::span<const std::string_view> names) {
    if (g_find_flag != nullptr) {
        g_allowed_flags.insert(g_allowed_flags.end(), names.begin(), names.end());
        return true;
    }
    PatchLog log("local flags");
    std::span<unsigned char> text = text_section(header_address);
    const auto calls = locate_flag_filter_calls(text);
    log.searched();
    const unsigned char* find = calls ? rel32_target(calls->at(0), 1, kRel32Length) : nullptr;
    const void* stub = find != nullptr && inside(text, find, 1) != nullptr
                           ? jump_near(calls->at(0), reinterpret_cast<const void*>(&allow_own_flags))
                           : nullptr;
    if (stub == nullptr) {
        log.skipped("the client drops Nightcap's own flags");
        return false;
    }
    g_find_flag = reinterpret_cast<FindFlag>(find);
    g_allowed_flags.assign(names.begin(), names.end());
    for (unsigned char* call : *calls) {
        if (!write_rel32(call, kCallRel32, stub)) {
            log.skipped("some of Nightcap's own flags may be dropped");
            return false;
        }
    }
    log.say(" applied: the client accepts Nightcap's %zu own flags", names.size());
    return true;
}

}
