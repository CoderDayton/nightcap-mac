// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/graphics/view_surfaces.h"

#include "nightcap/graphics/wayland_subsurfaces.h"
#include "x11_subwindows.h"

namespace nightcap::graphics {

std::unique_ptr<ViewSurfaces> ViewSurfaces::Open(SDL_Window* window, bool opaque) {
    if (std::unique_ptr<ViewSurfaces> made = X11Subwindows::Open(window, opaque)) return made;
    return WaylandSubsurfaces::Open(window, opaque);
}

}  // namespace nightcap::graphics
