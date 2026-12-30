// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <cstdint>
#include <filesystem>

#include "nightcap/base/result.h"
#include "nightcap/overlay/spot.h"

namespace nightcap::overlay {

inline constexpr float kSmallestSize = 0.5F;
inline constexpr float kLargestSize = 2.5F;

struct Style {
    float size = 1.0F;
    float opacity = 0.75F;  // of what is behind the text
    friend bool operator==(const Style&, const Style&) = default;
};

// Inside the limits and on a step of 5%, so a drag redraws the item a few times rather than at every pixel.
Style Stepped(Style style);

using Styles = std::array<Style, kItemCount>;

struct Saved {
    Spots spots;
    Styles styles;
    // Which of an item's parts were last on, for turning it on again. The item says what each bit is; 0 is never.
    std::array<std::uint32_t, kItemCount> parts{};
    friend bool operator==(const Saved&, const Saved&) = default;
};

// A missing file holds nothing; an entry that can't be used is left out.
Result<Saved> Load(const std::filesystem::path& file);
Result<void> Save(const std::filesystem::path& file, const Saved& saved);

}
