// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "window/held_motion.h"

#include <utility>

namespace nightcap::window {
namespace {

bool Same(WindowPoint a, WindowPoint b) { return a.x == b.x && a.y == b.y; }

}

std::optional<WindowPoint> HeldMotion::Take(WindowPoint at, WindowPoint delta, WindowPoint pinned) {
    if (!Same(delta, WindowPoint{})) {
        relative_ = true;
        return delta;
    }
    if (relative_ || Same(at, pinned)) return std::nullopt;
    // The pointer may have been elsewhere when the hold began, so the first position is only a start.
    const std::optional<WindowPoint> from = std::exchange(last_, at);
    if (!from || Same(*from, at)) return std::nullopt;
    return WindowPoint{at.x - from->x, at.y - from->y};
}

}
