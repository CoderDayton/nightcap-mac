// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <climits>
#include <cstddef>

namespace nightcap::audio {

using PullCallback = bool (*)(void* context, const void** data, std::size_t* size);

inline constexpr int kMaxBuffersPerRequest = 32;

template <typename Put>
std::size_t pull_request(std::size_t wanted, PullCallback pull, void* context, Put&& put) {
    std::size_t given = 0;
    for (int taken = 0; taken < kMaxBuffersPerRequest && given < wanted; ++taken) {
        const void* data = nullptr;
        std::size_t size = 0;
        if (!pull(context, &data, &size) || data == nullptr || size == 0) break;
        if (size > static_cast<std::size_t>(INT_MAX)) break;
        if (!put(data, static_cast<int>(size))) break;
        given += size;
    }
    return given;
}

}
