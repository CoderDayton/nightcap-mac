// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "nightcap/base/fd.h"
#include "nightcap/graphics/damage.h"

namespace nightcap::webview::panel {

using graphics::Box;

struct Pool {
    UniqueFd fd;
    std::int64_t size = 0;
};

struct Buffer {
    std::shared_ptr<Pool> pool;
    std::int64_t offset = 0;
    int width = 0, height = 0, stride = 0;
    bool opaque = false;

    bool valid() const;
};

// A surface's own copy of what its client painted, so the client may reuse or cut short its memory at any time.
struct Picture {
    int width = 0, height = 0;
    std::vector<std::uint32_t> pixels;

    bool copy(const Buffer& buffer, Box box);
};

void draw_picture(const Picture& picture, Box place, std::uint32_t* pixels, int stride, Box clip);

struct Region {
    std::vector<std::pair<bool, Box>> parts;
    bool contains(double x, double y) const;
};

struct Positioner {
    int width = 0, height = 0;
    Box anchor;
    std::uint32_t anchor_edge = 0, gravity = 0, adjustment = 0;
    int offset_x = 0, offset_y = 0;

    // The popup's place, kept inside `room`. All are in the parent window's coordinates.
    Box place(Box room) const;
};

enum class Role : std::uint8_t { kNone, kToplevel, kPopup, kCursor };

struct Surface {
    std::uint32_t id = 0;
    Role role = Role::kNone;
    std::uint32_t xdg = 0, role_object = 0;

    struct Pending {
        std::optional<std::uint32_t> buffer;
        std::vector<Box> damage, buffer_damage;
        std::vector<std::uint32_t> frames;
        std::optional<int> scale;
        std::optional<std::pair<int, int>> size;
        std::optional<std::optional<Region>> input;
        std::optional<Box> geometry;
    } pending;

    Picture picture;
    std::vector<std::uint32_t> frames;
    int scale = 1;
    std::pair<int, int> size{-1, -1};  // From its viewport, else from the picture.
    std::optional<Region> input;
    Box geometry;  // The window without its shadows.
    bool mapped = false;

    std::uint32_t configured = 0, acknowledged = 0;
    bool configure_again = false;

    std::uint32_t parent = 0;
    Box place;
    bool grabs = false;

    double width() const { return size.first > 0 ? size.first : picture.width / static_cast<double>(scale); }
    double height() const { return size.second > 0 ? size.second : picture.height / static_cast<double>(scale); }
};

}  // namespace nightcap::webview::panel
