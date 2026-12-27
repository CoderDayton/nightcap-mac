// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <SDL3/SDL_video.h>

namespace nightcap::window {

enum class Surface { kNone, kOpenGl, kVulkan };
// A window attached to another: a menu, a tooltip the pointer passes through, or a panel its maker puts on screen with
// `graphics::AttachedWindow`. None takes the keyboard.
enum class Popup { kNone, kMenu, kTooltip, kPanel };

struct WindowLook {
    Surface surface = Surface::kOpenGl;
    bool game = false;
    bool high_density = false;
    bool resizable = false;
    bool borderless = false;
    bool fullscreen = false;
    Popup popup = Popup::kNone;
};

SDL_WindowFlags WindowFlagsFor(const WindowLook& look);

}
