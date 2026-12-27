// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "window/window_flags.h"

namespace nightcap::window {

SDL_WindowFlags WindowFlagsFor(const WindowLook& look) {
    SDL_WindowFlags flags = SDL_WINDOW_HIDDEN;
    if (look.high_density) flags |= SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (look.surface == Surface::kOpenGl) flags |= SDL_WINDOW_OPENGL;
    if (look.surface == Surface::kVulkan) flags |= SDL_WINDOW_VULKAN;
    if (look.popup == Popup::kPanel) {
        return flags | SDL_WINDOW_NOT_FOCUSABLE | SDL_WINDOW_TRANSPARENT | SDL_WINDOW_BORDERLESS;
    }
    if (look.popup != Popup::kNone) {
        // Without SDL_WINDOW_TRANSPARENT, SDL tells the compositor that nothing shows through.
        return flags | SDL_WINDOW_NOT_FOCUSABLE | SDL_WINDOW_TRANSPARENT |
               (look.popup == Popup::kTooltip ? SDL_WINDOW_TOOLTIP : SDL_WINDOW_POPUP_MENU);
    }
    if (look.resizable || look.game) flags |= SDL_WINDOW_RESIZABLE;
    if (!look.game && look.borderless) flags |= SDL_WINDOW_BORDERLESS;
    if (look.fullscreen) flags |= SDL_WINDOW_FULLSCREEN;
    return flags;
}

}
