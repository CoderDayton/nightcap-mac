// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Title bar: turns off the client's own Mac title bar, so the window uses the desktop's and
// doesn't show two.

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <span>
#include <string_view>

#include "patches/patches.h"

namespace nightcap::run {
namespace {

constexpr std::int16_t kFeatureRegistration[] = {0x48, 0x8d, 0x35, X, X, X, X, 0x48, 0x8d, 0x0d, X, X, X, X, 0xba};
constexpr std::int16_t kFlagGetter[] = {0x55, 0x48, 0x89, 0xe5, 0x8a, 0x05, X, X, X, X, 0x5d, 0xc3};
constexpr std::string_view kCustomTitleBar = "CustomTitleBarM1Enabled";

bool feature_off() { return false; }

}

unsigned char* locate_engine_feature(std::span<unsigned char> text, std::span<unsigned char> strings,
                                     std::string_view name) {
    unsigned char* getter = nullptr;
    bool refused = false;
    for_each_rip_lea(text, [&](std::size_t at, const unsigned char* target) {
        unsigned char* site = text.data() + at;
        if (at + std::size(kFeatureRegistration) + 4 > text.size() || !matches(kFeatureRegistration, site) ||
            read_at<std::uint32_t>(site + std::size(kFeatureRegistration)) != name.size() ||
            !names_string(strings, target, name)) {
            return true;
        }
        unsigned char* found =
            inside(text, rel32_target(site + kLeaLength, sizeof kLeaRcx, kLeaLength), std::size(kFlagGetter));
        if (found == nullptr || !matches(kFlagGetter, found) || getter != nullptr) {
            refused = true;
            return false;
        }
        getter = found;
        return true;
    });
    return refused ? nullptr : getter;
}

unsigned char* locate_title_bar(std::span<unsigned char> text, std::span<unsigned char> strings) {
    return locate_engine_feature(text, strings, kCustomTitleBar);
}

void install_title_bar_patch(std::uintptr_t header_address) {
    PatchLog log("desktop title bar");
    unsigned char* getter = locate_title_bar(text_section(header_address), text_section(header_address, "__cstring"));
    if (getter == nullptr) return log.skipped();
    log.jump(getter, reinterpret_cast<const void*>(&feature_off));
}

}
