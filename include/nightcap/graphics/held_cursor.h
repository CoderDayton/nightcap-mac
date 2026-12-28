// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_GRAPHICS_HELD_CURSOR_H_
#define NIGHTCAP_GRAPHICS_HELD_CURSOR_H_

#include <memory>

struct SDL_Window;

namespace nightcap::graphics {

// A picture of the pointer, left where it was while the real one is locked. XWayland only locks a hidden pointer.
class HeldCursor {
public:
    // Taken before the pointer hides, and off the screen until `Show`. Null outside X11, or without a pointer to copy.
    static std::unique_ptr<HeldCursor> Take(SDL_Window* window);
    ~HeldCursor();
    HeldCursor(const HeldCursor&) = delete;
    HeldCursor& operator=(const HeldCursor&) = delete;

    void Show(bool visible);

private:
    struct Impl;
    explicit HeldCursor(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}

#endif
