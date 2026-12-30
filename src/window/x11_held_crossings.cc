// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "window/x11_held_crossings.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_system.h>

namespace nightcap::window {
namespace {

constexpr int kEnterNotify = 7;

// The start of every Xlib event, which spares the module Xlib's headers.
struct AnyEvent {
    int type;
    unsigned long serial;
    int send_event;
    void* display;
    unsigned long window;
};

unsigned long g_holder = 0;

bool PassesOn(void*, XEvent* event) {
    const auto* const any = reinterpret_cast<const AnyEvent*>(event);
    return any->type != kEnterNotify || any->window == g_holder;
}

}

void HoldCrossings(SDL_Window* window) {
    const Sint64 id = SDL_GetNumberProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0);
    if (id == 0) return;
    g_holder = static_cast<unsigned long>(id);
    SDL_SetX11EventHook(&PassesOn, nullptr);
}

void ReleaseCrossings() {
    if (g_holder == 0) return;
    g_holder = 0;
    SDL_SetX11EventHook(nullptr, nullptr);
}

}
