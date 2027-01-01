// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include "nightcap/overlay/input/pad_input.h"
#include "nightcap/overlay/input/picture.h"

namespace nightcap::overlay {

struct PadLook {
    KeyStyle style = KeyStyle::kKeycaps;  // kPill leaves out the controller around the buttons
    PadKind kind = PadKind::kXbox;
    float scale = 1.0F;  // pixels per point
    float opacity = 0.75F;
    friend bool operator==(const PadLook&, const PadLook&) = default;
};

// One bitmap: the controller at rest in its corner, and below it each part that changes.
struct PadPicture {
    struct Part {
        PadKey key = PadKey::kSouth;
        graphics::OverlayPiece piece;
    };
    struct Stick {
        graphics::OverlayPiece rest;
        graphics::OverlayPiece pressed;
        Point reach;  // from the middle, pushed all the way
    };

    // Lit from its foot as far as it is pulled, over the part at rest.
    struct Trigger {
        graphics::OverlayPiece full;
        float head = 0.0F;  // the rows of the overlay the pull runs between
        float foot = 0.0F;
    };

    std::shared_ptr<const graphics::OverlayBitmap> bitmap;
    std::shared_ptr<const graphics::OverlayBitmap> solid;
    Size size;
    float radius = 0.0F;
    std::vector<Part> lit;
    std::vector<Part> loose;  // these move when pressed, so they show only until then
    std::array<Stick, 2> sticks;
    std::array<Trigger, 2> triggers;  // left, right
};

// `id` is the bitmap's; the solid one takes the next.
PadPicture PaintPad(const PadLook& look, std::uint64_t id);

}
