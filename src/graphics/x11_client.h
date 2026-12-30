// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Xlib's stable ABI, declared here so the build needs no X11 headers, and called through the copies SDL has loaded.

#ifndef NIGHTCAP_GRAPHICS_X11_CLIENT_H_
#define NIGHTCAP_GRAPHICS_X11_CLIENT_H_

#include <SDL3/SDL_video.h>

#include <cstddef>

namespace nightcap::graphics::x11 {

using Id = unsigned long;

struct Image {
    int width, height, xoffset, format;
    char* data;
    int byte_order, bitmap_unit, bitmap_bit_order, bitmap_pad, depth, bytes_per_line, bits_per_pixel;
    unsigned long red_mask, green_mask, blue_mask;
    char* user;
    void* calls[6];
};

struct Attributes {
    int x, y, width, height, border_width, depth;
    void* visual;
    Id root;
    int kind, bit_gravity, win_gravity, backing_store;
    unsigned long backing_planes, backing_pixel;
    int save_under;
    Id colormap;
    int map_installed, map_state;
    long all_event_masks, your_event_mask, do_not_propagate_mask;
    int override_redirect;
    void* screen;
};

struct SetAttributes {
    Id background_pixmap;
    unsigned long background_pixel;
    Id border_pixmap;
    unsigned long border_pixel;
    int bit_gravity, win_gravity, backing_store;
    unsigned long backing_planes, backing_pixel;
    int save_under;
    long event_mask, do_not_propagate_mask;
    int override_redirect;
    Id colormap, cursor;
};

struct VisualInfo {
    void* visual;
    Id id;
    int screen, depth, kind;
    unsigned long red_mask, green_mask, blue_mask;
    int colormap_size, bits_per_rgb;
};

struct CursorImage {
    short x, y;
    unsigned short width, height, hot_x, hot_y;
    unsigned long serial;
    unsigned long* pixels;
    Id atom;
    const char* name;
};

struct KeyboardState {
    unsigned char group;
    unsigned char rest[63];
};

using ErrorHandler = int (*)(void* display, void* error);

struct Xlib {
    int (*flush)(void*);
    int (*get_attributes)(void*, Id, Attributes*);
    Id (*create_window)(void*, Id, int, int, unsigned, unsigned, unsigned, int, unsigned, void*, unsigned long,
                        SetAttributes*);
    int (*destroy_window)(void*, Id);
    int (*map)(void*, Id);
    int (*unmap)(void*, Id);
    int (*move_resize)(void*, Id, int, int, unsigned, unsigned);
    int (*raise)(void*, Id);
    int (*restack)(void*, Id*, int);
    Id (*create_pixmap)(void*, Id, unsigned, unsigned, unsigned);
    int (*free_pixmap)(void*, Id);
    void* (*create_gc)(void*, Id, unsigned long, void*);
    int (*free_gc)(void*, void*);
    int (*set_foreground)(void*, void*, unsigned long);
    int (*fill)(void*, Id, void*, int, int, unsigned, unsigned);
    int (*copy_area)(void*, Id, Id, void*, int, int, unsigned, unsigned, int, int);
    int (*init_image)(Image*);
    int (*put_image)(void*, Id, void*, Image*, int, int, int, int, unsigned, unsigned);
    Image* (*get_image)(void*, Id, int, int, unsigned, unsigned, unsigned long, int);
    int (*set_background)(void*, Id, Id);
    int (*clear_area)(void*, Id, int, int, unsigned, unsigned, int);
    int (*query_pointer)(void*, Id, Id*, Id*, int*, int*, int*, int*, unsigned*);
    Id (*default_root)(void*);
    int (*default_screen)(void*);
    Id (*atom)(void*, const char*, int);
    Id (*selection_owner)(void*, Id);
    int (*set_property)(void*, Id, Id, Id, int, int, const unsigned char*, int);
    int (*delete_property)(void*, Id, Id);
    int (*set_transient_for)(void*, Id, Id);
    ErrorHandler (*set_error_handler)(ErrorHandler);
    Id (*key_symbol)(void*, unsigned char, int, int);
    int (*keyboard_state)(void*, unsigned, KeyboardState*);
    int (*match_visual)(void*, int, int, int, VisualInfo*);
    Id (*create_colormap)(void*, Id, void*, int);
    int (*free_colormap)(void*, Id);
    int (*free)(void*);
    // Of libXfixes.
    CursorImage* (*cursor_image)(void*);
    Id (*create_region)(void*, void*, int);
    void (*destroy_region)(void*, Id);
    void (*set_shape_region)(void*, Id, int, int, int, Id);
    // Of libXcomposite; null without it.
    void (*redirect_window)(void*, Id, int);
};

// Null unless SDL runs on X11.
const Xlib* Load();

void* DisplayOf(SDL_Window* window);
Id WindowOf(SDL_Window* window);

// Puts 32-bit pixels, rows `stride` bytes apart, at `x`, `y` in a pixmap of that depth.
void Upload(const Xlib& xlib, void* display, Id pixmap, void* gc, int depth, const void* pixels, std::size_t stride,
            int x, int y, int width, int height);
void FreeImage(Image* image);
// The pointer goes to what is behind the window.
void PassPointer(const Xlib& xlib, void* display, Id window);

}  // namespace nightcap::graphics::x11

#endif
