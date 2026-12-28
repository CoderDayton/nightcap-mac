// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_GRAPHICS_DAMAGE_H_
#define NIGHTCAP_GRAPHICS_DAMAGE_H_

#include <algorithm>
#include <cstddef>
#include <vector>

namespace nightcap::graphics {

// Pixels from (x0, y0) up to, not including, (x1, y1).
struct Box {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;

    bool empty() const { return x0 >= x1 || y0 >= y1; }
    bool contains(const Box& b) const { return x0 <= b.x0 && y0 <= b.y0 && x1 >= b.x1 && y1 >= b.y1; }
    bool operator==(const Box&) const = default;
};

// What changed in a picture since it was last shown. Past kMost pieces, their bounding box.
class Damage {
public:
    static constexpr std::size_t kMost = 16;

    void Add(Box box) {
        if (box.empty() || std::ranges::any_of(boxes_, [&](const Box& held) { return held.contains(box); })) return;
        std::erase_if(boxes_, [&](const Box& held) { return box.contains(held); });
        if (boxes_.size() == kMost) {
            for (const Box& held : boxes_) {
                box = {
                    std::min(box.x0, held.x0), std::min(box.y0, held.y0), std::max(box.x1, held.x1),
                    std::max(box.y1, held.y1)};
            }
            boxes_.clear();
        }
        boxes_.push_back(box);
    }
    void Add(const Damage& other) {
        for (const Box& box : other.boxes_) Add(box);
    }
    void Clear() { boxes_.clear(); }
    bool empty() const { return boxes_.empty(); }
    const std::vector<Box>& boxes() const { return boxes_; }

private:
    std::vector<Box> boxes_;
};

}  // namespace nightcap::graphics

#endif
