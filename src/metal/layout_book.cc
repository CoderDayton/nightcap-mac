// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "layout_book.h"

#include <algorithm>
#include <cstdint>

namespace nightcap::metal {
namespace {

std::size_t Hash(const Texture* texture) {
    return static_cast<std::size_t>((reinterpret_cast<std::uintptr_t>(texture) >> 4) * 0x9E3779B97F4A7C15ULL);
}

}

LayoutBook::Page& LayoutBook::Of(Texture& texture) {
    if (slots_.empty()) Rehash(64);
    const std::size_t mask = slots_.size() - 1;
    std::size_t at = Hash(&texture) & mask;
    for (; slots_[at] != 0; at = (at + 1) & mask) {
        Page& page = pages_[slots_[at] - 1];
        if (page.texture == &texture) return page;
    }
    const VkImageLayout recorded = texture.recorded_layout();
    pages_.push_back({&texture, texture.weak_from_this().lock(), recorded, recorded});
    // Kept at most half full, so a probe ends within a slot or two.
    slots_[at] = static_cast<std::uint32_t>(pages_.size());
    if (pages_.size() * 2 > slots_.size()) Rehash(slots_.size() * 2);
    return pages_.back();
}

void LayoutBook::Rehash(std::size_t slots) {
    slots_.assign(slots, 0);
    const std::size_t mask = slots - 1;
    for (std::size_t i = 0; i < pages_.size(); ++i) {
        std::size_t at = Hash(pages_[i].texture) & mask;
        while (slots_[at] != 0) at = (at + 1) & mask;
        slots_[at] = static_cast<std::uint32_t>(i + 1);
    }
}

void LayoutBook::Clear() {
    pages_.clear();
    std::fill(slots_.begin(), slots_.end(), 0);
}

}
