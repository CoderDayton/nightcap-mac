// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_GRAPHICS_WINDOW_ACTIVATION_H_
#define NIGHTCAP_GRAPHICS_WINDOW_ACTIVATION_H_

#include <string>

struct SDL_Window;

namespace nightcap::graphics {

// Gives `window` the focus with the activation token of the click that asked for it, which another process was
// started with. False off Wayland, or when the compositor takes no tokens. Main thread only.
bool ActivateWindow(SDL_Window* window, const std::string& token);

}  // namespace nightcap::graphics

#endif
