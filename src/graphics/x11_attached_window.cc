// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "x11_attached_window.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_mouse.h>

#include "x11_client.h"

namespace nightcap::graphics {
namespace {

// The desktop keeps the panel over its owner, but doesn't move it along.
class X11AttachedWindow final : public AttachedWindow {
public:
    X11AttachedWindow(SDL_Window* window, SDL_Window* owner)
        : window_(window), owner_(owner), id_(SDL_GetWindowID(window)) {
        SDL_GetWindowPosition(owner_, &owner_x_, &owner_y_);
        // SDL's own parenting would destroy the panel with its owner.
        const x11::Xlib& x = *x11::Load();
        x.set_transient_for(x11::DisplayOf(window_), x11::WindowOf(window_), x11::WindowOf(owner_));
        SDL_AddEventWatch(&X11AttachedWindow::Watch, this);
    }
    ~X11AttachedWindow() override { SDL_RemoveEventWatch(&X11AttachedWindow::Watch, this); }

    void Show(bool visible) override {
        if (visible) Put();
    }
    void OwnerInUse(bool) override {}
    void Settle() override {
        int x = 0, y = 0;
        SDL_GetWindowPosition(owner_, &x, &y);
        if (x == owner_x_ && y == owner_y_) return;
        owner_x_ = x, owner_y_ = y;
        Put();
    }
    void Move(int x, int y) override {
        if (x == x_ && y == y_) return;
        x_ = x, y_ = y;
        Put();
    }
    int x() const override { return x_; }
    int y() const override { return y_; }
    void Pointer(float& x, float& y) const override { x = pointer_x_, y = pointer_y_; }

private:
    void Put() { SDL_SetWindowPosition(window_, owner_x_ + x_, owner_y_ + y_); }

    static bool SDLCALL Watch(void* data, SDL_Event* event) {
        auto& self = *static_cast<X11AttachedWindow*>(data);
        if (event->type == SDL_EVENT_MOUSE_MOTION && event->motion.windowID == self.id_) {
            if (event->motion.state != 0) {
                // The panel may be following the pointer, so the place in it is out of date.
                SDL_GetGlobalMouseState(&self.pointer_x_, &self.pointer_y_);
                self.pointer_x_ -= static_cast<float>(self.owner_x_);
                self.pointer_y_ -= static_cast<float>(self.owner_y_);
            } else {
                self.Note(event->motion.x, event->motion.y);
            }
        }
        if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN && event->button.windowID == self.id_) {
            self.Note(event->button.x, event->button.y);
        }
        return true;
    }
    void Note(float x, float y) {
        pointer_x_ = x + static_cast<float>(x_);
        pointer_y_ = y + static_cast<float>(y_);
    }

    SDL_Window* window_;
    SDL_Window* owner_;
    SDL_WindowID id_;
    int owner_x_ = 0, owner_y_ = 0;
    int x_ = 0, y_ = 0;
    float pointer_x_ = 0, pointer_y_ = 0;
};

}

std::unique_ptr<AttachedWindow> OpenX11AttachedWindow(SDL_Window* window, SDL_Window* owner) {
    if (window == nullptr || owner == nullptr || x11::Load() == nullptr) return nullptr;
    return std::make_unique<X11AttachedWindow>(window, owner);
}

}  // namespace nightcap::graphics
