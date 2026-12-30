// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "nightcap/overlay/canvas.h"
#include "nightcap/overlay/saved.h"
#include "nightcap/overlay/spot.h"

namespace nightcap::overlay {

enum class Button : std::uint8_t { kNone, kReset, kClose, kEye, kSize, kOpacity };

struct ToolbarLook {
    float scale = 1.0F;
    Button hot = Button::kNone;
    bool nothing_on = false;
    std::string key;  // the one that closes edit mode, named under the X
};

// Rectangles are inside the bitmap.
struct Toolbar {
    std::shared_ptr<const graphics::OverlayBitmap> bitmap;
    Rect reset;
    Rect close;
};

struct CardLook {
    float scale = 1.0F;
    std::string name;
    Style style;
    Button hot = Button::kNone;
    friend bool operator==(const CardLook&, const CardLook&) = default;
};

struct Card {
    std::shared_ptr<const graphics::OverlayBitmap> bitmap;
    Rect eye;
    Rect size;
    Rect opacity;
    float track = 0.0F;
    float track_length = 0.0F;
};

float SizeAt(float along);  // 0 to 1 along its slider
float AlongSize(float size);

// Edit mode's own pictures. Without a font they have no bitmap.
class Panels {
public:
    explicit Panels(TextDrawer text) : text_(std::move(text)) {}

    Toolbar PaintToolbar(const ToolbarLook& look);
    Card PaintCard(const CardLook& look);
    std::shared_ptr<const graphics::OverlayBitmap> PaintGrip(float scale, bool hot);

private:
    TextDrawer text_;
    std::uint64_t ids_ = 0;
};

}
