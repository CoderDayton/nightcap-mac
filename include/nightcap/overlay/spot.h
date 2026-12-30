// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

#include "nightcap/base/result.h"

namespace nightcap::overlay {

enum class Item : std::uint8_t { kLocation, kStats };
inline constexpr std::size_t kItemCount = 2;

struct Size {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

struct Rect {
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;

    bool Contains(std::int32_t px, std::int32_t py) const {
        return px >= x && py >= y && px - x < static_cast<std::int64_t>(width) &&
               py - y < static_cast<std::int64_t>(height);
    }
    friend bool operator==(const Rect&, const Rect&) = default;
};

enum class Edge : std::uint8_t { kNear, kMiddle, kFar };

// Where the player dragged an item: how far it is from the closest edge or middle of the view on each axis, in points,
// so it keeps its place when the resolution or the scale changes.
struct Spot {
    Edge x_edge = Edge::kNear;
    float x = 0.0F;
    Edge y_edge = Edge::kNear;
    float y = 0.0F;
    // The position setting it was dragged from. Choosing another in Settings takes the item back.
    std::string base;
    friend bool operator==(const Spot&, const Spot&) = default;
};

using Spots = std::array<std::optional<Spot>, kItemCount>;

Spot SpotOf(const Rect& item, Size view, float scale);
Rect PlaceAt(const Spot& spot, Size item, Size view, float scale);

// A missing file holds no spots; an entry that can't be used is left out.
Result<Spots> LoadSpots(const std::filesystem::path& file);
Result<void> SaveSpots(const std::filesystem::path& file, const Spots& spots);

}
