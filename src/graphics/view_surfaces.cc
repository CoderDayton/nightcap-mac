// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/graphics/view_surfaces.h"

#include "nightcap/graphics/wayland_subsurfaces.h"
#include "x11_subwindows.h"

namespace nightcap::graphics {

std::unique_ptr<ViewSurfaces> ViewSurfaces::Open(SDL_Window* window, bool opaque) {
    if (std::unique_ptr<ViewSurfaces> made = X11Subwindows::Open(window, opaque)) return made;
    std::unique_ptr<WaylandSubsurfaces> made = WaylandSubsurfaces::Open(window, opaque);
    if (made != nullptr) made->CutToWindow();
    return made;
}

bool ViewSurfaces::MustCut(SDL_Window* window) { return X11Subwindows::MustCut(window); }

}  // namespace nightcap::graphics
