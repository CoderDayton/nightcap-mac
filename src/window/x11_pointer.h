// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>

#include "window/mouse_grab.h"

struct SDL_Window;

namespace nightcap::window {

// Keeps the X pointer on one spot of an X11 window while the grab shows it.
// Relative mode leaves the real pointer free on X11, and a moving cursor under
// a turning camera looks wrong. Pointer barriers fence it into one pixel, so
// the server never moves it while raw motion still turns the camera. Without
// XFixes it is warped back each pass instead; warps make no raw motion.
class X11Pointer final {
public:
    explicit X11Pointer(SDL_Window* window) : window_(window) {}
    ~X11Pointer() { Release(); }
    X11Pointer(const X11Pointer&) = delete;
    X11Pointer& operator=(const X11Pointer&) = delete;

    // Holds the pointer at `at`, in window coordinates.
    bool Hold(WindowPoint at);
    // Lets the pointer move again.
    void Release();

private:
    bool Fence(void* display, int root_x, int root_y);

    SDL_Window* window_;
    void* display_ = nullptr;
    std::array<unsigned long, 4> barriers_{};
    bool fenced_ = false;
    int fence_x_ = 0, fence_y_ = 0;
    int window_x_ = 0, window_y_ = 0;
};

}
