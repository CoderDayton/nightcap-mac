// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "x11_window_drag.h"

#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_stdinc.h>

#include <span>

#include "x11_client.h"

namespace nightcap::graphics {
namespace {

using x11::Id;

// The window of this app under the pointer, as a step.
DragStep Under() {
    DragStep step{DragStep::Kind::kOutside};
    const x11::Xlib* const x = x11::Load();
    int count = 0;
    SDL_Window** const all = SDL_GetWindows(&count);
    const std::span<SDL_Window*> windows(all, all != nullptr ? static_cast<std::size_t>(count) : 0);
    if (x != nullptr && !windows.empty()) {
        void* const display = x11::DisplayOf(windows.front());
        // The way down goes through other apps' windows, which may close meanwhile: by default that ends the program.
        const x11::ErrorHandler before = x->set_error_handler([](void*, void*) { return 0; });
        Id at = x->default_root(display);
        while (at != 0 && step.window == 0) {
            Id root = 0, child = 0;
            int root_x = 0, root_y = 0, inside_x = 0, inside_y = 0;
            unsigned buttons = 0;
            if (x->query_pointer(display, at, &root, &child, &root_x, &root_y, &inside_x, &inside_y, &buttons) == 0)
                break;
            for (SDL_Window* const window : windows) {
                if (x11::WindowOf(window) != at) continue;
                step = {
                    DragStep::Kind::kOver, SDL_GetWindowID(window), static_cast<double>(inside_x),
                    static_cast<double>(inside_y)};
            }
            at = child;
        }
        x->set_error_handler(before);
    }
    SDL_free(all);
    return step;
}

}  // namespace

bool X11WindowDrag::Start() {
    if (runs_ || SDL_GetMouseState(nullptr, nullptr) == 0) return false;
    runs_ = true;
    last_ = {DragStep::Kind::kOutside};
    return true;
}

std::vector<DragStep> X11WindowDrag::TakeSteps() {
    if (!runs_) return {};
    DragStep now = Under();
    // SDL's own count, so the release it reports is taken out of the events in the same turn.
    if (SDL_GetMouseState(nullptr, nullptr) == 0) {
        runs_ = false;
        now.kind = now.window != 0 ? DragStep::Kind::kDropped : DragStep::Kind::kCancelled;
        return {now};
    }
    if (now.kind == last_.kind && now.window == last_.window && now.x == last_.x && now.y == last_.y) return {};
    last_ = now;
    return {now};
}

}  // namespace nightcap::graphics
