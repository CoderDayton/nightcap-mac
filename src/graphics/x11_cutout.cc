// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "x11_cutout.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>

namespace nightcap::graphics {
namespace {

constexpr int kBoundingShape = 0;
constexpr int kViewable = 2;
constexpr int kZPixmap = 2;
constexpr std::chrono::milliseconds kBetweenReads{50};
constexpr std::chrono::milliseconds kShownWithin{150};
constexpr int kMostFailures = 5;
// Half clear counts as clear, which also leaves out a soft shadow.
constexpr std::uint32_t kLeastAlpha = 0x80;

}  // namespace

bool X11Cutout::Needs(const x11::Xlib& xlib, void* display, const x11::Attributes& window) {
    if (window.depth != 32 || xlib.redirect_window == nullptr) return false;
    const std::string compositor = "_NET_WM_CM_S" + std::to_string(xlib.default_screen(display));
    return xlib.selection_owner(display, xlib.atom(display, compositor.c_str(), 0)) == 0;
}

X11Cutout::X11Cutout(const x11::Xlib& xlib, void* display, x11::Id window)
    : x_(xlib), display_(display), window_(window) {
    const x11::Id nothing = x_.create_region(display_, nullptr, 0);
    x_.set_shape_region(display_, window_, kBoundingShape, 0, 0, nothing);
    x_.destroy_region(display_, nothing);
}

bool X11Cutout::Due(Clock::time_point now) const {
    return !Settled() && failures_ < kMostFailures && now - read_ >= kBetweenReads;
}

void X11Cutout::Cut(std::span<const Part> parts, Clock::time_point now) {
    const Clock::rep changed = changed_.load(std::memory_order_acquire);
    read_ = now;
    // By default Xlib ends the process on an error, and a picture may be resized while it is read.
    const x11::ErrorHandler before = x_.set_error_handler([](void*, void*) { return 0; });
    x11::Attributes at{};
    if (x_.get_attributes(display_, window_, &at) == 0 || at.map_state != kViewable) {
        // It is painted again when it is shown.
        settled_ = changed;
        x_.set_error_handler(before);
        return;
    }
    drawn_.assign(static_cast<std::size_t>(at.width) * static_cast<std::size_t>(at.height), 0);
    const bool read = std::ranges::all_of(parts, [&](const Part& part) { return Mark(part, at.width, at.height); });
    x_.set_error_handler(before);
    if (!read) {
        if (++failures_ < kMostFailures) return;
        x_.set_shape_region(display_, window_, kBoundingShape, 0, 0, 0);
        x_.flush(display_);
        settled_ = changed;
        return;
    }
    failures_ = 0;
    std::vector<Rectangle> shown;
    std::vector<Rectangle> above, row;
    for (int y = 0; y < at.height; ++y) {
        row.clear();
        const auto line = std::span(drawn_).subspan(static_cast<std::size_t>(y) * static_cast<std::size_t>(at.width),
                                                    static_cast<std::size_t>(at.width));
        for (auto from = std::ranges::find(line, 1); from != line.end();) {
            const auto to = std::find(from, line.end(), 0);
            row.push_back(
                {static_cast<short>(from - line.begin()), static_cast<short>(y), static_cast<unsigned short>(to - from),
                 1});
            from = std::find(to, line.end(), 1);
        }
        const bool same = !row.empty() && std::ranges::equal(row, above, [](const Rectangle& a, const Rectangle& b) {
            return a.x == b.x && a.width == b.width;
        });
        if (same) {
            for (std::size_t i = shown.size() - row.size(); i < shown.size(); ++i) ++shown[i].height;
        } else {
            shown.insert(shown.end(), row.begin(), row.end());
        }
        std::swap(above, row);
    }
    Apply(std::move(shown));
    const auto since = now.time_since_epoch() - Clock::duration(changed);
    if (since >= kShownWithin) settled_ = changed;
}

bool X11Cutout::Mark(const Part& part, int width, int height) {
    const int left = std::max(part.x, 0), top = std::max(part.y, 0);
    const int right = std::min(part.x + part.width, width), bottom = std::min(part.y + part.height, height);
    if (left >= right || top >= bottom) return true;
    const auto place = [&](int x, int y) {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x);
    };
    if (part.drawable == 0) {
        for (int y = top; y < bottom; ++y)
            std::fill_n(drawn_.begin() + static_cast<std::ptrdiff_t>(place(left, y)), right - left, 1);
        return true;
    }
    x11::Image* const image =
        x_.get_image(display_, part.drawable, left - part.x, top - part.y, static_cast<unsigned>(right - left),
                     static_cast<unsigned>(bottom - top), ~0UL, kZPixmap);
    if (image == nullptr) return false;
    const bool usable = image->bits_per_pixel == 32;
    for (int y = top; usable && y < bottom; ++y) {
        const auto* const row = reinterpret_cast<const std::uint32_t*>(
            image->data + static_cast<std::ptrdiff_t>(y - top) * image->bytes_per_line);
        for (int x = left; x < right; ++x) {
            if (row[x - left] >> 24 >= kLeastAlpha) drawn_[place(x, y)] = 1;
        }
    }
    x11::FreeImage(image);
    return usable;
}

void X11Cutout::Apply(std::vector<Rectangle> shown) {
    if (shown == shown_) return;
    shown_ = std::move(shown);
    const x11::Id region = x_.create_region(display_, shown_.data(), static_cast<int>(shown_.size()));
    x_.set_shape_region(display_, window_, kBoundingShape, 0, 0, region);
    x_.destroy_region(display_, region);
    x_.flush(display_);
}

}  // namespace nightcap::graphics
