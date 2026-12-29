// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <optional>

#include "window/mouse_grab.h"

namespace nightcap::window {

// The pointer's motion while a window holds it. Some compositors, like niri inside another desktop, send no relative
// motion for a locked pointer and keep sending its position; the motion then comes from the positions.
class HeldMotion final {
public:
    void Begin() { last_.reset(); }
    // SDL gives a position no delta. `pinned` is where the pointer is held, which SDL reports after each warp there.
    std::optional<WindowPoint> Take(WindowPoint at, WindowPoint delta, WindowPoint pinned);

private:
    // Where the compositor last put the pointer in this hold.
    std::optional<WindowPoint> last_;
    // A compositor that has sent relative motion always does, and its positions would count twice.
    bool relative_ = false;
};

}
