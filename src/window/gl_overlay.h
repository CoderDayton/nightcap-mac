// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

struct SDL_Window;

namespace nightcap::window {

// Draws the current overlay onto the window's back buffer, leaving the game's GL
// state as it found it. Call with the window's context current, before the swap.
void DrawGlOverlay(SDL_Window* window);

}
