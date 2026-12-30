// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "nightcap/overlay/canvas.h"
#include "nightcap/overlay/controls.h"
#include "nightcap/overlay/saved.h"
#include "nightcap/overlay/spot.h"

namespace nightcap::overlay {

// Each option on a card is a button of its own, from kFirstOption up in the order of Card::options.
enum class Button : std::uint8_t { kNone, kReset, kClose, kSwitch, kSize, kOpacity, kGrip, kFirstOption };
inline constexpr std::size_t kButtonCount = 8;

struct ToolbarLook {
    float scale = 1.0F;
    bool nothing_on = false;
    bool pulling = false;
    std::string key;  // the one that closes edit mode, named under the X
};

// Rectangles are inside the bitmap.
struct Toolbar {
    std::shared_ptr<const graphics::OverlayBitmap> bitmap;
    Rect reset;
    Rect close;
    Point cross;  // the middle of the X
};

struct CardLook {
    float scale = 1.0F;
    std::string name;
    Style style;
    std::vector<Choice> choices;
    friend bool operator==(const CardLook&, const CardLook&) = default;
};

struct Card {
    struct Option {
        Rect at;
        std::size_t choice = 0;
        std::size_t option = 0;
        bool is_switch = false;
    };

    std::shared_ptr<const graphics::OverlayBitmap> bitmap;
    Rect toggle;
    std::vector<Option> options;
    Rect size;
    Rect opacity;
    Point size_knob;
    Point opacity_knob;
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
    std::shared_ptr<const graphics::OverlayBitmap> PaintGrip(float scale);
    // Fades in over `button` while the pointer is on it, middle to middle.
    std::shared_ptr<const graphics::OverlayBitmap> PaintGlow(Button button, float scale);

private:
    std::shared_ptr<const graphics::OverlayBitmap> PaintDot(float size, float scale);

    TextDrawer text_;
    std::uint64_t ids_ = 0;
};

}
