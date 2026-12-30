// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <SDL3/SDL_hints.h>

#include <string>

#include "nightcap/graphics/clear_popup.h"
#include "x11_client.h"

namespace nightcap::graphics {

SDL_Window* CreateClearPopup(SDL_Window* parent, int x, int y, int width, int height, SDL_WindowFlags flags) {
    constexpr int kDepth = 32, kTrueColor = 4;
    const x11::Xlib* const xlib = x11::Load();
    void* const display = xlib != nullptr ? x11::DisplayOf(parent) : nullptr;
    x11::VisualInfo look{};
    const bool asks = display != nullptr && (flags & SDL_WINDOW_OPENGL) == 0 &&
                      SDL_GetHint(SDL_HINT_VIDEO_X11_WINDOW_VISUALID) == nullptr &&
                      xlib->match_visual(display, xlib->default_screen(display), kDepth, kTrueColor, &look) != 0;
    if (asks) SDL_SetHint(SDL_HINT_VIDEO_X11_WINDOW_VISUALID, std::to_string(look.id).c_str());
    SDL_Window* const made = SDL_CreatePopupWindow(parent, x, y, width, height, flags);
    if (asks) SDL_ResetHint(SDL_HINT_VIDEO_X11_WINDOW_VISUALID);
    return made;
}

}  // namespace nightcap::graphics
