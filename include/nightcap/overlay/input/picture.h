// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "nightcap/graphics/overlay_source.h"
#include "nightcap/overlay/canvas.h"
#include "nightcap/overlay/input/keys.h"
#include "nightcap/overlay/spot.h"

namespace nightcap::overlay {

enum class KeyStyle : std::uint8_t { kKeycaps, kOutline, kPill };
enum class KeyPreset : std::uint8_t { kMovement, kAction, kFull };
enum class MouseParts : std::uint8_t { kOff, kClicks, kMovement };

struct KeysLook {
    KeyStyle style = KeyStyle::kKeycaps;
    KeyPreset preset = KeyPreset::kAction;
    MouseParts mouse = MouseParts::kMovement;
    float scale = 1.0F;  // pixels per point
    float opacity = 0.75F;
    Letters letters = CurrentLetters();
    friend bool operator==(const KeysLook&, const KeysLook&) = default;
};

// Every key at rest and, beside that in the same bitmap, every key lit. Showing it takes one upload; from then on a
// press only adds a piece.
struct KeysPicture {
    struct Lit {
        Key key = Key::kW;
        graphics::OverlayPiece piece;
    };

    std::shared_ptr<const graphics::OverlayBitmap> bitmap;
    std::shared_ptr<const graphics::OverlayBitmap> solid;
    Size size;
    float radius = 0.0F;
    std::vector<Lit> lit;
    std::optional<graphics::OverlayPiece> dot;
    float reach = 0.0F;
};

// Nothing without a font. `id` is the bitmap's; the solid one takes the next.
std::optional<KeysPicture> PaintKeys(const KeysLook& look, const TextDrawer& text, std::uint64_t id);

}
