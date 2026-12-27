// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "window/theme_cursor.h"

#include <dlfcn.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>

namespace nightcap::window {
namespace {

constexpr int kDefaultSize = 24;
constexpr int kLargestSize = 256;

// libXcursor's own types. Pixels are ARGB, premultiplied.
struct XcursorImage {
    unsigned int version, size, width, height, hot_x, hot_y, delay;
    unsigned int* pixels;
};
struct XcursorImages {
    int count;
    XcursorImage** images;
    char* name;
};

struct Xcursor {
    XcursorImages* (*load)(const char* name, const char* theme, int size) = nullptr;
    void (*destroy)(XcursorImages* images) = nullptr;
};

const Xcursor& Library() {
    static const Xcursor library = [] {
        Xcursor out;
        if (void* const handle = dlopen("libXcursor.so.1", RTLD_LAZY | RTLD_LOCAL)) {
            out.load = reinterpret_cast<decltype(out.load)>(dlsym(handle, "XcursorLibraryLoadImages"));
            out.destroy = reinterpret_cast<decltype(out.destroy)>(dlsym(handle, "XcursorImagesDestroy"));
        }
        return out;
    }();
    return library;
}

CursorImage Straight(const XcursorImage& from) {
    CursorImage out{from.width, from.height, from.hot_x, from.hot_y, {}};
    const std::size_t count = static_cast<std::size_t>(from.width) * from.height;
    out.rgba.reserve(count * 4);
    for (std::size_t i = 0; i < count; ++i) {
        const unsigned int pixel = from.pixels[i];
        const unsigned int alpha = pixel >> 24;
        for (const unsigned int shift : {16U, 8U, 0U}) {
            const unsigned int channel = pixel >> shift & 0xffU;
            out.rgba.push_back(
                static_cast<std::uint8_t>(alpha == 0 ? 0U : std::min(255U, (channel * 255U + alpha / 2) / alpha)));
        }
        out.rgba.push_back(static_cast<std::uint8_t>(alpha));
    }
    return out;
}

}

std::vector<CursorImage> LoadThemeCursor(const CursorTheme& theme, std::initializer_list<const char*> names) {
    const Xcursor& library = Library();
    if (library.load == nullptr || library.destroy == nullptr) return {};

    // The desktop's settings, then the environment, as SDL picks its own cursors.
    int size = theme.size;
    if (const char* set = std::getenv("XCURSOR_SIZE"); size <= 0 && set != nullptr) size = std::atoi(set);
    size = size <= 0 ? kDefaultSize : std::min(size, kLargestSize);
    const char* const name = theme.name.empty() ? std::getenv("XCURSOR_THEME") : theme.name.c_str();

    std::vector<CursorImage> out;
    for (const char* const cursor : names) {
        for (const double scale : {1.0, 1.25, 1.5, 2.0, 3.0}) {
            XcursorImages* const images = library.load(cursor, name, static_cast<int>(std::lround(size * scale)));
            if (images == nullptr) break;
            if (images->count > 0) {
                const XcursorImage& first = *images->images[0];
                if (out.empty() || first.width > out.back().width) out.push_back(Straight(first));
            }
            library.destroy(images);
        }
        if (!out.empty()) break;
    }
    return out;
}

}
