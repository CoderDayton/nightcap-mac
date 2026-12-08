// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "window/stock_cursors.h"

#include <SDL3/SDL.h>

#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace nightcap::window {
namespace {

// Two PNG decoders may round differently; a recoloured cursor differs by far more.
constexpr int kAlphaSlack = 1;
constexpr int kColourSlack = 8;

bool SamePixels(const CursorImage& a, const CursorImage& b) {
    if (a.width != b.width || a.height != b.height || a.rgba.size() != b.rgba.size()) return false;
    for (std::size_t at = 0; at < a.rgba.size(); at += 4) {
        if (std::abs(a.rgba[at + 3] - b.rgba[at + 3]) > kAlphaSlack) return false;
        if (a.rgba[at + 3] == 0) continue;
        for (std::size_t channel = 0; channel < 3; ++channel) {
            if (std::abs(a.rgba[at + channel] - b.rgba[at + channel]) > kColourSlack) return false;
        }
    }
    return true;
}

}

bool StockCursors::Add(const char* png, CursorShape shape) {
    SDL_Surface* loaded = SDL_LoadPNG(png);
    if (loaded == nullptr) return false;
    SDL_Surface* rgba = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(loaded);
    if (rgba == nullptr) return false;
    CursorImage image;
    image.width = static_cast<std::uint32_t>(rgba->w);
    image.height = static_cast<std::uint32_t>(rgba->h);
    const std::size_t row = static_cast<std::size_t>(image.width) * 4;
    image.rgba.resize(row * image.height);
    for (std::uint32_t y = 0; y < image.height; ++y) {
        std::memcpy(image.rgba.data() + row * y,
                    static_cast<const std::uint8_t*>(rgba->pixels) + static_cast<std::size_t>(rgba->pitch) * y, row);
    }
    SDL_DestroySurface(rgba);
    stock_.push_back(Stock{std::move(image), shape});
    return true;
}

std::optional<CursorShape> StockCursors::Match(const CursorImage& image) const {
    for (const Stock& stock : stock_) {
        if (SamePixels(stock.image, image)) return stock.shape;
    }
    return std::nullopt;
}

}
