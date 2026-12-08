// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "window/x11_pointer.h"

#include <SDL3/SDL.h>
#include <dlfcn.h>

#include <cmath>

namespace nightcap::window {
namespace {

using XWindow = unsigned long;
using QueryPointerFn = int (*)(void*, XWindow, XWindow*, XWindow*, int*, int*, int*, int*, unsigned int*);
using WarpPointerFn = int (*)(void*, XWindow, XWindow, int, int, unsigned int, unsigned int, int, int);
using FlushFn = int (*)(void*);

struct Xlib {
    QueryPointerFn query_pointer = nullptr;
    WarpPointerFn warp_pointer = nullptr;
    FlushFn flush = nullptr;
    bool ready() const { return query_pointer != nullptr && warp_pointer != nullptr && flush != nullptr; }
};

// SDL's X11 driver has libX11 loaded already; borrow its copy rather than link it.
const Xlib& Load() {
    static const Xlib xlib = [] {
        Xlib out;
        void* handle = dlopen("libX11.so.6", RTLD_LAZY | RTLD_NOLOAD);
        if (handle == nullptr) return out;
        out.query_pointer = reinterpret_cast<QueryPointerFn>(dlsym(handle, "XQueryPointer"));
        out.warp_pointer = reinterpret_cast<WarpPointerFn>(dlsym(handle, "XWarpPointer"));
        out.flush = reinterpret_cast<FlushFn>(dlsym(handle, "XFlush"));
        return out;
    }();
    return xlib;
}

}

bool X11Pointer::Hold(WindowPoint at) {
    const Xlib& xlib = Load();
    if (!xlib.ready()) return false;
    const SDL_PropertiesID properties = SDL_GetWindowProperties(window_);
    void* display = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr);
    const auto xwindow = static_cast<XWindow>(SDL_GetNumberProperty(properties, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0));
    if (display == nullptr || xwindow == 0) return false;

    float density = SDL_GetWindowPixelDensity(window_);
    if (density <= 0.0F) density = 1.0F;
    const int x = static_cast<int>(std::lround(at.x * density));
    const int y = static_cast<int>(std::lround(at.y * density));

    XWindow root = 0, child = 0;
    int root_x = 0, root_y = 0, window_x = 0, window_y = 0;
    unsigned int buttons = 0;
    if (xlib.query_pointer(display, xwindow, &root, &child, &root_x, &root_y, &window_x, &window_y, &buttons) == 0) {
        return false;
    }
    if (window_x == x && window_y == y) return true;
    xlib.warp_pointer(display, 0, xwindow, 0, 0, 0, 0, x, y);
    xlib.flush(display);
    return true;
}

}
