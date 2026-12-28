// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_GRAPHICS_X11_ATTACHED_WINDOW_H_
#define NIGHTCAP_GRAPHICS_X11_ATTACHED_WINDOW_H_

#include <memory>

#include "nightcap/graphics/attached_window.h"

namespace nightcap::graphics {

// Null unless SDL runs on X11.
std::unique_ptr<AttachedWindow> OpenX11AttachedWindow(SDL_Window* window, SDL_Window* owner);

}  // namespace nightcap::graphics

#endif
