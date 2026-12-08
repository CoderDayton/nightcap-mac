// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

namespace nightcap::settings::common {

inline constexpr std::uint64_t kHashSeed = 14695981039346656037ULL;

inline std::uint64_t Hash64(std::string_view bytes, std::uint64_t hash = kHashSeed) {
    for (const char c : bytes) {
        hash ^= static_cast<unsigned char>(c);
        hash *= 1099511628211ULL;
    }
    return hash;
}

inline std::string HashHex(std::uint64_t hash) {
    char out[17];
    std::snprintf(out, sizeof(out), "%016llx", static_cast<unsigned long long>(hash));
    return out;
}

}
