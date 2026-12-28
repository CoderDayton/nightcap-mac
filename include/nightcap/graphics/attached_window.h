// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_GRAPHICS_ATTACHED_WINDOW_H_
#define NIGHTCAP_GRAPHICS_ATTACHED_WINDOW_H_

#include <memory>

struct SDL_Window;

namespace nightcap::graphics {

// An SDL window that floats over another and is placed by the app. On Wayland, while its owner is in use it is shown on
// a popup, which can stick out of the owner but is above every app. Otherwise it becomes part of the owner, so other
// apps cover both; KWin cuts off what sticks out of a window with round corners, so one that does stays on the popup.
// For the main thread. Must go before either window does.
class AttachedWindow {
public:
    static bool Available(SDL_Window* owner);
    // On Wayland, `window` was made with SDL's custom surface role. Hidden until `Show`.
    static std::unique_ptr<AttachedWindow> Open(SDL_Window* window, SDL_Window* owner);
    AttachedWindow() = default;
    virtual ~AttachedWindow() = default;
    AttachedWindow(const AttachedWindow&) = delete;
    AttachedWindow& operator=(const AttachedWindow&) = delete;

    virtual void Show(bool visible) = 0;
    // Whether the owner is the window in use. Waits for the mouse buttons to be let go: the change ends their drag.
    virtual void OwnerInUse(bool in_use) = 0;
    virtual void Settle() = 0;
    virtual void Move(int x, int y) = 0;
    virtual int x() const = 0;
    virtual int y() const = 0;
    // From the owner's top-left. Pointer events count from where the window system had this window then, which a move
    // only changes a little later.
    virtual void Pointer(float& x, float& y) const = 0;
};

}  // namespace nightcap::graphics

#endif
