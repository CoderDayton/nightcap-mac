// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <optional>
#include <span>

namespace nightcap::overlay {

// All along one axis, in pixels.
struct Neighbour {
    std::int32_t at = 0;
    std::uint32_t size = 0;
    bool beside = false;  // level with the item on the other axis, so they can sit next to each other
};

struct Snapped {
    std::int32_t at = 0;
    std::optional<std::int32_t> guide;  // the line it lined up with
    friend bool operator==(const Snapped&, const Snapped&) = default;
};

// To the middle and the margins of the view and to the other items, whichever is closest, or with `grid` to the grid.
Snapped Snap(std::int32_t at, std::uint32_t size, std::uint32_t view, float scale, bool grid,
             std::span<const Neighbour> others);

}
