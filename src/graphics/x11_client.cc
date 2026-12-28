// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "x11_client.h"

#include <SDL3/SDL_properties.h>
#include <dlfcn.h>

#include <string_view>

namespace nightcap::graphics::x11 {
namespace {

template <typename T>
bool Find(void* library, const char* name, T& out) {
    out = library != nullptr ? reinterpret_cast<T>(dlsym(library, name)) : nullptr;
    return out != nullptr;
}

const Xlib* LoadOnce() {
    static Xlib x{};
    void* const core = dlopen("libX11.so.6", RTLD_NOW | RTLD_LOCAL);
    void* const fixes = dlopen("libXfixes.so.3", RTLD_NOW | RTLD_LOCAL);
    Find(dlopen("libXcomposite.so.1", RTLD_NOW | RTLD_LOCAL), "XCompositeRedirectWindow", x.redirect_window);
    const bool all =
        Find(core, "XFlush", x.flush) && Find(core, "XGetWindowAttributes", x.get_attributes) &&
        Find(core, "XCreateWindow", x.create_window) && Find(core, "XDestroyWindow", x.destroy_window) &&
        Find(core, "XMapWindow", x.map) && Find(core, "XUnmapWindow", x.unmap) &&
        Find(core, "XMoveResizeWindow", x.move_resize) && Find(core, "XRaiseWindow", x.raise) &&
        Find(core, "XRestackWindows", x.restack) && Find(core, "XCreatePixmap", x.create_pixmap) &&
        Find(core, "XFreePixmap", x.free_pixmap) && Find(core, "XCreateGC", x.create_gc) &&
        Find(core, "XFreeGC", x.free_gc) && Find(core, "XSetForeground", x.set_foreground) &&
        Find(core, "XFillRectangle", x.fill) && Find(core, "XCopyArea", x.copy_area) &&
        Find(core, "XInitImage", x.init_image) && Find(core, "XPutImage", x.put_image) &&
        Find(core, "XSetWindowBackgroundPixmap", x.set_background) && Find(core, "XClearArea", x.clear_area) &&
        Find(core, "XQueryPointer", x.query_pointer) && Find(core, "XDefaultRootWindow", x.default_root) &&
        Find(core, "XDefaultScreen", x.default_screen) && Find(core, "XInternAtom", x.atom) &&
        Find(core, "XGetSelectionOwner", x.selection_owner) && Find(core, "XChangeProperty", x.set_property) &&
        Find(core, "XDeleteProperty", x.delete_property) && Find(core, "XSetTransientForHint", x.set_transient_for) &&
        Find(core, "XSetErrorHandler", x.set_error_handler) && Find(core, "XkbKeycodeToKeysym", x.key_symbol) &&
        Find(core, "XkbGetState", x.keyboard_state) && Find(fixes, "XFixesCreateRegion", x.create_region) &&
        Find(fixes, "XFixesDestroyRegion", x.destroy_region) &&
        Find(fixes, "XFixesSetWindowShapeRegion", x.set_shape_region);
    return all ? &x : nullptr;
}

}  // namespace

const Xlib* Load() {
    const char* const driver = SDL_GetCurrentVideoDriver();
    if (driver == nullptr || std::string_view(driver) != "x11") return nullptr;
    static const Xlib* const loaded = LoadOnce();
    return loaded;
}

void* DisplayOf(SDL_Window* window) {
    return SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr);
}

Id WindowOf(SDL_Window* window) {
    return static_cast<Id>(
        SDL_GetNumberProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0));
}

}  // namespace nightcap::graphics::x11
