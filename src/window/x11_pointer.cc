// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "window/x11_pointer.h"

#include <SDL3/SDL.h>
#include <dlfcn.h>

#include <cmath>

namespace nightcap::window {
namespace {

using XWindow = unsigned long;
using Barrier = unsigned long;
using QueryPointerFn = int (*)(void*, XWindow, XWindow*, XWindow*, int*, int*, int*, int*, unsigned int*);
using WarpPointerFn = int (*)(void*, XWindow, XWindow, int, int, unsigned int, unsigned int, int, int);
using FlushFn = int (*)(void*);
using CreateBarrierFn = Barrier (*)(void*, XWindow, int, int, int, int, int, int, int*);
using DestroyBarrierFn = void (*)(void*, Barrier);

// XFixes barrier directions a pointer may cross.
constexpr int kPositiveX = 1, kPositiveY = 2, kNegativeX = 4, kNegativeY = 8;
// Barrier lines span the whole root, so the pointer can't slip round a corner.
constexpr int kRootEdge = 32767;

struct Xlib {
    QueryPointerFn query_pointer = nullptr;
    WarpPointerFn warp_pointer = nullptr;
    FlushFn flush = nullptr;
    CreateBarrierFn create_barrier = nullptr;
    DestroyBarrierFn destroy_barrier = nullptr;
    bool ready() const { return query_pointer != nullptr && warp_pointer != nullptr && flush != nullptr; }
    bool fences() const { return create_barrier != nullptr && destroy_barrier != nullptr; }
};

// SDL's X11 driver has libX11 and libXfixes loaded already, and has agreed the XFixes version barriers need;
// borrow its copies rather than link them.
const Xlib& Load() {
    static const Xlib xlib = [] {
        Xlib out;
        if (void* x11 = dlopen("libX11.so.6", RTLD_LAZY | RTLD_NOLOAD)) {
            out.query_pointer = reinterpret_cast<QueryPointerFn>(dlsym(x11, "XQueryPointer"));
            out.warp_pointer = reinterpret_cast<WarpPointerFn>(dlsym(x11, "XWarpPointer"));
            out.flush = reinterpret_cast<FlushFn>(dlsym(x11, "XFlush"));
        }
        if (void* xfixes = dlopen("libXfixes.so.3", RTLD_LAZY | RTLD_NOLOAD)) {
            out.create_barrier = reinterpret_cast<CreateBarrierFn>(dlsym(xfixes, "XFixesCreatePointerBarrier"));
            out.destroy_barrier = reinterpret_cast<DestroyBarrierFn>(dlsym(xfixes, "XFixesDestroyPointerBarrier"));
        }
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
    int window_x = 0, window_y = 0;
    SDL_GetWindowPosition(window_, &window_x, &window_y);
    if (fenced_ && x == fence_x_ && y == fence_y_ && window_x == window_x_ && window_y == window_y_) return true;
    Release();

    XWindow root = 0, child = 0;
    int root_x = 0, root_y = 0, inside_x = 0, inside_y = 0;
    unsigned int buttons = 0;
    if (xlib.query_pointer(display, xwindow, &root, &child, &root_x, &root_y, &inside_x, &inside_y, &buttons) == 0) {
        return false;
    }
    // Warps pass through barriers, so the pointer goes in before the fence goes up round it.
    if (inside_x != x || inside_y != y) xlib.warp_pointer(display, 0, xwindow, 0, 0, 0, 0, x, y);
    if (xlib.fences() && Fence(display, root_x - inside_x + x, root_y - inside_y + y)) {
        fence_x_ = x;
        fence_y_ = y;
        window_x_ = window_x;
        window_y_ = window_y;
    }
    xlib.flush(display);
    return true;
}

bool X11Pointer::Fence(void* display, int root_x, int root_y) {
    const Xlib& xlib = Load();
    const auto xwindow = static_cast<XWindow>(
        SDL_GetNumberProperty(SDL_GetWindowProperties(window_), SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0));
    barriers_ = {
        xlib.create_barrier(display, xwindow, root_x, 0, root_x, kRootEdge, kPositiveX, 0, nullptr),
        xlib.create_barrier(display, xwindow, root_x + 1, 0, root_x + 1, kRootEdge, kNegativeX, 0, nullptr),
        xlib.create_barrier(display, xwindow, 0, root_y, kRootEdge, root_y, kPositiveY, 0, nullptr),
        xlib.create_barrier(display, xwindow, 0, root_y + 1, kRootEdge, root_y + 1, kNegativeY, 0, nullptr),
    };
    display_ = display;
    fenced_ = true;
    for (const Barrier barrier : barriers_) {
        if (barrier == 0) {
            Release();
            return false;
        }
    }
    return true;
}

void X11Pointer::Release() {
    if (!fenced_) return;
    const Xlib& xlib = Load();
    for (Barrier& barrier : barriers_) {
        if (barrier != 0) xlib.destroy_barrier(display_, barrier);
        barrier = 0;
    }
    xlib.flush(display_);
    fenced_ = false;
}

}
