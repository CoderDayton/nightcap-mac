// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <string>

namespace nightcap::platform {

struct KeyEvent {
    bool pressed = false;
    bool repeat = false;
    std::uint32_t scancode = 0;
    std::uint32_t keycode = 0;
    std::uint32_t modifiers = 0;
};

struct TextInputEvent {
    std::string text;
};

struct TextEditingEvent {
    std::string text;
    int start = -1;
    int length = -1;
};

}
