// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "window/mouse_grab.h"

struct SDL_Window;

namespace nightcap::window {

// Keeps the X pointer on one spot of an X11 window while the grab shows it.
// Relative mode leaves the real pointer free on X11, and a moving cursor under
// a turning camera looks wrong. XWarpPointer makes no raw motion, so holding
// never turns the camera.
class X11Pointer final {
public:
    explicit X11Pointer(SDL_Window* window) : window_(window) {}

    // Moves the pointer back to `at`, in window coordinates, if it has left it.
    bool Hold(WindowPoint at);

private:
    SDL_Window* window_;
};

}
