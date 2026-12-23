// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "panel/surface.h"

#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cmath>

namespace nightcap::webview::panel {
namespace {

constexpr int kMostSide = 16384;

enum Edge : std::uint32_t { kTop = 1, kBottom, kLeft, kRight, kTopLeft, kBottomLeft, kTopRight, kBottomRight };
enum Adjust : std::uint32_t { kSlideX = 1, kSlideY = 2, kFlipX = 4, kFlipY = 8, kResizeX = 16, kResizeY = 32 };

int across(std::uint32_t edge) {
    if (edge == kLeft || edge == kTopLeft || edge == kBottomLeft) return -1;
    return edge == kRight || edge == kTopRight || edge == kBottomRight ? 1 : 0;
}
int down(std::uint32_t edge) {
    if (edge == kTop || edge == kTopLeft || edge == kTopRight) return -1;
    return edge == kBottom || edge == kBottomLeft || edge == kBottomRight ? 1 : 0;
}

// One axis of a popup's place: from `low` for `size`.
struct Span {
    int low, size;
    bool fits(int from, int to) const { return low >= from && low + size <= to; }
};

Span place_span(int size, int anchor_low, int anchor_high, int edge, int gravity, int offset, int from, int to,
                bool flip, bool slide, bool resize) {
    const auto at = [&](int e, int g, int o) {
        const int point = e < 0 ? anchor_low : e > 0 ? anchor_high : (anchor_low + anchor_high) / 2;
        return Span{point + o - (g < 0 ? size : g > 0 ? 0 : size / 2), size};
    };
    Span out = at(edge, gravity, offset);
    if (out.fits(from, to)) return out;
    if (flip) {
        if (const Span flipped = at(-edge, -gravity, -offset); flipped.fits(from, to)) return flipped;
    }
    if (slide) out.low = std::max(std::min(out.low, to - size), from);
    if (resize && !out.fits(from, to)) {
        const int low = std::clamp(out.low, from, to - 1);
        out = {low, std::max(std::min(out.low + out.size, to) - low, 1)};
    }
    return out;
}

std::uint32_t over(std::uint32_t top, std::uint32_t under) {
    const std::uint32_t alpha = top >> 24;
    if (alpha == 0xff) return top;
    if (top == 0) return under;
    const std::uint32_t rest = 255 - alpha;
    std::uint32_t out = 0;
    for (int shift = 0; shift < 32; shift += 8) {
        const std::uint32_t mixed = (top >> shift & 0xff) + ((under >> shift & 0xff) * rest + 127) / 255;
        out |= std::min(mixed, 255u) << shift;
    }
    return out;
}

Box intersect(Box a, Box b) {
    return {std::max(a.x0, b.x0), std::max(a.y0, b.y0), std::min(a.x1, b.x1), std::min(a.y1, b.y1)};
}

}  // namespace

bool Buffer::valid() const {
    return pool != nullptr && offset >= 0 && width > 0 && height > 0 && width <= kMostSide && height <= kMostSide &&
           stride % 4 == 0 && stride / 4 >= width && offset + std::int64_t{stride} * height <= pool->size;
}

bool Picture::copy(const Buffer& buffer, Box box) {
    if (width != buffer.width || height != buffer.height) {
        width = buffer.width;
        height = buffer.height;
        pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 0);
        box = {0, 0, width, height};
    }
    box = intersect(box, {0, 0, width, height});
    if (box.empty()) return true;
    const std::size_t across = static_cast<std::size_t>(box.x1 - box.x0);
    // Whole rows arrive in one read; a page scrolls and repaints full width.
    const bool whole = across == static_cast<std::size_t>(width) && buffer.stride == width * 4;
    const int step = whole ? box.y1 - box.y0 : 1;
    for (int y = box.y0; y < box.y1; y += step) {
        std::uint32_t* const row =
            pixels.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + box.x0;
        const std::size_t count = across * static_cast<std::size_t>(step);
        auto* to = reinterpret_cast<char*>(row);
        std::size_t left = count * 4;
        off_t from = buffer.offset + std::int64_t{y} * buffer.stride + std::int64_t{box.x0} * 4;
        while (left > 0) {
            const ssize_t got = ::pread(buffer.pool->fd.get(), to, left, from);
            if (got < 0 && errno == EINTR) continue;
            if (got <= 0) return false;
            to += got, from += got, left -= static_cast<std::size_t>(got);
        }
        if (buffer.opaque) std::for_each(row, row + count, [](std::uint32_t& pixel) { pixel |= 0xff000000u; });
    }
    return true;
}

void draw_picture(const Picture& picture, Box place, std::uint32_t* pixels, int stride, Box clip) {
    clip = intersect(clip, place);
    const int width = place.x1 - place.x0, height = place.y1 - place.y0;
    if (clip.empty() || picture.width <= 0 || picture.height <= 0) return;
    const auto source = [&](int y) {
        return picture.pixels.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(picture.width);
    };
    const auto target = [&](int y) { return pixels + static_cast<std::ptrdiff_t>(y) * stride; };
    if (width == picture.width && height == picture.height) {
        for (int y = clip.y0; y < clip.y1; ++y) {
            const std::uint32_t* from = source(y - place.y0) + (clip.x0 - place.x0);
            std::uint32_t* const to = target(y) + clip.x0;
            std::transform(from, from + (clip.x1 - clip.x0), to, to, over);
        }
        return;
    }
    // Averages the source pixels under each target one, weighted by how much of each lies under it.
    const double step_x = picture.width / static_cast<double>(width);
    const double step_y = picture.height / static_cast<double>(height);
    for (int y = clip.y0; y < clip.y1; ++y) {
        const double top = (y - place.y0) * step_y, bottom = top + step_y;
        for (int x = clip.x0; x < clip.x1; ++x) {
            const double left = (x - place.x0) * step_x, right = left + step_x;
            double sum[4] = {}, total = 0;
            for (int sy = static_cast<int>(top); sy < std::min<double>(bottom, picture.height); ++sy) {
                const double tall = std::min(bottom, sy + 1.0) - std::max<double>(top, sy);
                for (int sx = static_cast<int>(left); sx < std::min<double>(right, picture.width); ++sx) {
                    const double weight = tall * (std::min(right, sx + 1.0) - std::max<double>(left, sx));
                    const std::uint32_t pixel = source(sy)[sx];
                    for (int c = 0; c < 4; ++c) sum[c] += weight * (pixel >> (8 * c) & 0xff);
                    total += weight;
                }
            }
            if (total <= 0) continue;
            std::uint32_t mixed = 0;
            for (int c = 0; c < 4; ++c) mixed |= static_cast<std::uint32_t>(std::lround(sum[c] / total)) << (8 * c);
            std::uint32_t& to = target(y)[x];
            to = over(mixed, to);
        }
    }
}

bool Region::contains(double x, double y) const {
    bool inside = false;
    for (const auto& [add, box] : parts) {
        if (x >= box.x0 && x < box.x1 && y >= box.y0 && y < box.y1) inside = add;
    }
    return inside;
}

Box Positioner::place(Box room) const {
    const Span x =
        place_span(width, anchor.x0, anchor.x1, across(anchor_edge), across(gravity), offset_x, room.x0, room.x1,
                   (adjustment & kFlipX) != 0, (adjustment & kSlideX) != 0, (adjustment & kResizeX) != 0);
    const Span y =
        place_span(height, anchor.y0, anchor.y1, down(anchor_edge), down(gravity), offset_y, room.y0, room.y1,
                   (adjustment & kFlipY) != 0, (adjustment & kSlideY) != 0, (adjustment & kResizeY) != 0);
    return {x.low, y.low, x.low + x.size, y.low + y.size};
}

}  // namespace nightcap::webview::panel
