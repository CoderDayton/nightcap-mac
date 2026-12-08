// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <vector>

namespace nightcap {

struct CursorImage {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t hot_x = 0;
    std::uint32_t hot_y = 0;
    std::vector<std::uint8_t> rgba;
};

}
