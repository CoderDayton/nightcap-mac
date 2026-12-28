// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>

#include "nightcap/graphics/held_cursor.h"
#include "x11_client.h"

namespace nightcap::graphics {

using x11::Id;

struct HeldCursor::Impl {
    const x11::Xlib& x;
    void* display;
    Id window = 0, colormap = 0;
    bool shown = false;

    ~Impl() {
        if (window != 0) x.destroy_window(display, window);
        if (colormap != 0) x.free_colormap(display, colormap);
        x.flush(display);
    }
};

HeldCursor::HeldCursor(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
HeldCursor::~HeldCursor() = default;

std::unique_ptr<HeldCursor> HeldCursor::Take(SDL_Window* window) {
    const x11::Xlib* const x = x11::Load();
    void* const display = x != nullptr && window != nullptr ? x11::DisplayOf(window) : nullptr;
    if (display == nullptr) return nullptr;
    constexpr int kDepth = 32, kTrueColor = 4;
    x11::VisualInfo look{};
    if (x->match_visual(display, x->default_screen(display), kDepth, kTrueColor, &look) == 0) return nullptr;
    x11::CursorImage* const cursor = x->cursor_image(display);
    if (cursor == nullptr) return nullptr;
    const int width = cursor->width, height = cursor->height;
    const int left = cursor->x - cursor->hot_x, top = cursor->y - cursor->hot_y;
    // Premultiplied ARGB, each pixel in a long.
    std::vector<std::uint32_t> pixels(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    std::transform(cursor->pixels, cursor->pixels + pixels.size(), pixels.begin(),
                   [](unsigned long pixel) { return static_cast<std::uint32_t>(pixel); });
    x->free(cursor);
    if (std::ranges::all_of(pixels, [](std::uint32_t pixel) { return pixel == 0; })) return nullptr;

    std::unique_ptr<Impl> impl(new Impl{*x, display});
    const Id root = x->default_root(display);
    impl->colormap = x->create_colormap(display, root, look.visual, 0);
    constexpr unsigned long kBorderPixel = 1UL << 3, kOverrideRedirect = 1UL << 9, kColormap = 1UL << 13;
    x11::SetAttributes set{};
    set.override_redirect = 1;
    set.colormap = impl->colormap;
    const auto wide = static_cast<unsigned>(width), high = static_cast<unsigned>(height);
    impl->window = x->create_window(display, root, left, top, wide, high, 0, kDepth, 1, look.visual,
                                    kBorderPixel | kOverrideRedirect | kColormap, &set);
    if (impl->window == 0) return nullptr;

    const Id picture = x->create_pixmap(display, impl->window, wide, high, kDepth);
    void* const gc = x->create_gc(display, picture, 0, nullptr);
    x11::Upload(*x, display, picture, gc, kDepth, pixels.data(), wide * 4, 0, 0, width, height);
    x->set_background(display, impl->window, picture);
    x->free_gc(display, gc);
    x->free_pixmap(display, picture);

    x11::PassPointer(*x, display, impl->window);
    // Desktops draw no shadow or animation for a drag's icon.
    constexpr Id kAtom = 4;
    const Id icon = x->atom(display, "_NET_WM_WINDOW_TYPE_DND", 0);
    x->set_property(display, impl->window, x->atom(display, "_NET_WM_WINDOW_TYPE", 0), kAtom, 32, 0,
                    reinterpret_cast<const unsigned char*>(&icon), 1);
    return std::unique_ptr<HeldCursor>(new HeldCursor(std::move(impl)));
}

void HeldCursor::Show(bool visible) {
    Impl& s = *impl_;
    if (std::exchange(s.shown, visible) == visible) return;
    if (visible) {
        s.x.map(s.display, s.window);
    } else {
        s.x.unmap(s.display, s.window);
    }
    s.x.flush(s.display);
}

}
