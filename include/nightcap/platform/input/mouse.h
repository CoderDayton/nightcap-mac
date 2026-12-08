// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>

namespace nightcap::platform {

struct MouseMotionEvent {
    float x = 0.0f;
    float y = 0.0f;
    float delta_x = 0.0f;
    float delta_y = 0.0f;
    std::uint32_t buttons = 0;
    bool relative = false;
};

struct MouseButtonEvent {
    bool pressed = false;
    std::uint8_t button = 0;
    std::uint8_t clicks = 0;
    float x = 0.0f;
    float y = 0.0f;
    bool relative = false;
};

struct MouseWheelEvent {
    float delta_x = 0.0f;
    float delta_y = 0.0f;
    float mouse_x = 0.0f;
    float mouse_y = 0.0f;
    bool relative = false;
};

struct PointerCrossingEvent {
    bool entered = false;
};

}
