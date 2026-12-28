// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_GRAPHICS_X11_WINDOW_DRAG_H_
#define NIGHTCAP_GRAPHICS_X11_WINDOW_DRAG_H_

#include <vector>

#include "nightcap/graphics/window_drag.h"

namespace nightcap::graphics {

// X11 keeps telling the pressed window about the pointer, wherever it is, and says which window it is over when asked.
class X11WindowDrag {
public:
    bool Start();
    bool runs() const { return runs_; }
    std::vector<DragStep> TakeSteps();
    // The button's own release still comes from SDL.
    void Cancel() { runs_ = false; }

private:
    bool runs_ = false;
    DragStep last_{DragStep::Kind::kOutside};
};

}  // namespace nightcap::graphics

#endif
