// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

struct SDL_Window;

namespace nightcap::window {

// Keeps SDL from seeing the pointer enter any window but `window`, which holds it, on X11. For every window entered
// SDL applies that window's own grab, and one without a grab drops the holder's. The server answers each change with
// another crossing, so with a menu under the pointer the event pump never ends.
void HoldCrossings(SDL_Window* window);
void ReleaseCrossings();

}
