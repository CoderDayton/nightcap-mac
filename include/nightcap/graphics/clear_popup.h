// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_GRAPHICS_CLEAR_POPUP_H_
#define NIGHTCAP_GRAPHICS_CLEAR_POPUP_H_

#include <SDL3/SDL_video.h>

namespace nightcap::graphics {

// SDL_CreatePopupWindow, with room for alpha on X11 too, where SDL only does that for OpenGL windows.
SDL_Window* CreateClearPopup(SDL_Window* parent, int x, int y, int width, int height, SDL_WindowFlags flags);

}  // namespace nightcap::graphics

#endif
