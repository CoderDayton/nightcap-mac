// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "window/sdl_mouse.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <utility>

#include "nightcap/graphics/surface_commits.h"
#include "window/theme_cursor.h"
#include "window/x11_held_crossings.h"

namespace nightcap::window {
namespace {

CursorTheme (*g_read_theme)() = nullptr;

SDL_Surface* SurfaceOf(const CursorImage& image) {
    return SDL_CreateSurfaceFrom(static_cast<int>(image.width), static_cast<int>(image.height), SDL_PIXELFORMAT_RGBA32,
                                 const_cast<std::uint8_t*>(image.rgba.data()), static_cast<int>(image.width * 4));
}

SDL_Cursor* HandCursor(CursorShape shape) {
    const CursorTheme theme = g_read_theme != nullptr ? g_read_theme() : CursorTheme{};
    const std::vector<CursorImage> images = shape == CursorShape::kOpenHand
                                                ? LoadThemeCursor(theme, {"grab", "openhand"})
                                                : LoadThemeCursor(theme, {"grabbing", "closedhand"});
    if (images.empty()) return nullptr;
    SDL_Surface* const surface = SurfaceOf(images.front());
    if (surface == nullptr) return nullptr;
    for (std::size_t i = 1; i < images.size(); ++i) {
        SDL_Surface* const sharper = SurfaceOf(images[i]);
        if (sharper == nullptr) continue;
        SDL_AddSurfaceAlternateImage(surface, sharper);
        SDL_DestroySurface(sharper);
    }
    SDL_Cursor* const cursor =
        SDL_CreateColorCursor(surface, static_cast<int>(images.front().hot_x), static_cast<int>(images.front().hot_y));
    SDL_DestroySurface(surface);
    return cursor;
}

std::uint64_t Digest(const CursorImage& image) {
    std::uint64_t digest = 1469598103934665603ULL;
    const auto mix = [&digest](std::uint64_t value) {
        digest ^= value;
        digest *= 1099511628211ULL;
    };
    mix(image.width);
    mix(image.height);
    mix(image.hot_x);
    mix(image.hot_y);
    for (const std::uint8_t byte : image.rgba) mix(byte);
    return digest;
}

// gamescope calls a cursor hidden when every pixel's alpha is 0, so this has the least alpha above it.
const CursorImagePtr& Veil() {
    static const CursorImagePtr veil = [] {
        auto image = std::make_shared<CursorImage>();
        image->width = image->height = 16;
        image->rgba.assign(std::size_t{16} * 16 * 4, 0);
        for (std::size_t i = 3; i < image->rgba.size(); i += 4) image->rgba[i] = 1;
        return image;
    }();
    return veil;
}

bool SamePicture(const CursorImage& a, const CursorImage& b) {
    return a.width == b.width && a.height == b.height && a.hot_x == b.hot_x && a.hot_y == b.hot_y && a.rgba == b.rgba;
}

}

void ReadCursorThemeWith(CursorTheme (*read)()) { g_read_theme = read; }

SdlCursorCache::~SdlCursorCache() {
    for (SDL_Cursor* cursor : system_) {
        if (cursor != nullptr) SDL_DestroyCursor(cursor);
    }
    for (const Custom& custom : custom_) SDL_DestroyCursor(custom.cursor);
}

SDL_Cursor* SdlCursorCache::Resolve(CursorShape shape, const CursorImagePtr& image) {
    SDL_Cursor* cursor = shape == CursorShape::kCustom && image != nullptr ? Build(image) : nullptr;
    if (cursor == nullptr) cursor = System(shape == CursorShape::kCustom ? CursorShape::kArrow : shape);
    if (cursor != nullptr) in_use_ = cursor;
    return cursor;
}

SDL_Cursor* SdlCursorCache::System(CursorShape shape) {
    SDL_SystemCursor id = SDL_SYSTEM_CURSOR_DEFAULT;
    switch (shape) {
    case CursorShape::kPointer: id = SDL_SYSTEM_CURSOR_POINTER; break;
    case CursorShape::kText: id = SDL_SYSTEM_CURSOR_TEXT; break;
    case CursorShape::kCrosshair: id = SDL_SYSTEM_CURSOR_CROSSHAIR; break;
    case CursorShape::kResizeEastWest: id = SDL_SYSTEM_CURSOR_EW_RESIZE; break;
    case CursorShape::kResizeNorthSouth: id = SDL_SYSTEM_CURSOR_NS_RESIZE; break;
    case CursorShape::kResizeNeSw: id = SDL_SYSTEM_CURSOR_NESW_RESIZE; break;
    case CursorShape::kResizeNwSe: id = SDL_SYSTEM_CURSOR_NWSE_RESIZE; break;
    case CursorShape::kNotAllowed: id = SDL_SYSTEM_CURSOR_NOT_ALLOWED; break;
    case CursorShape::kOpenHand:
    case CursorShape::kClosedHand:
    case CursorShape::kMove: id = SDL_SYSTEM_CURSOR_MOVE; break;
    case CursorShape::kHidden:
    case CursorShape::kArrow:
    case CursorShape::kCustom: break;
    }
    const auto slot = static_cast<std::size_t>(shape);
    if (system_[slot] == nullptr && (shape == CursorShape::kOpenHand || shape == CursorShape::kClosedHand)) {
        system_[slot] = HandCursor(shape);
    }
    if (system_[slot] == nullptr) system_[slot] = SDL_CreateSystemCursor(id);
    return system_[slot];
}

void OutsideCursor::Show(CursorShape shape, const CursorImagePtr& image, bool hidden) {
    if (!shown_) before_ = SDL_GetCursor(), was_visible_ = SDL_CursorVisible(), shown_ = true;
    if (hidden || shape == CursorShape::kHidden) {
        if (SDL_CursorVisible()) SDL_HideCursor();
        return;
    }
    // SDL_SetCursor goes to the compositor even when nothing changed, and this runs every poll.
    SDL_Cursor* const cursor = cache_.Resolve(shape, image);
    if (cursor != nullptr && cursor != SDL_GetCursor()) SDL_SetCursor(cursor);
    if (!SDL_CursorVisible()) SDL_ShowCursor();
}

void OutsideCursor::Restore() {
    if (!shown_) return;
    shown_ = false;
    if (before_ != nullptr) SDL_SetCursor(before_);
    if (was_visible_) {
        SDL_ShowCursor();
    } else {
        SDL_HideCursor();
    }
}

void OutsideLock::Follow(SDL_Window* window, bool xwayland) {
    if (window == window_) return;
    Release();
    if (window == nullptr) return;
    SDL_SetHint(SDL_HINT_MOUSE_EMULATE_WARP_WITH_RELATIVE, "0");
    // XWayland can't hold a visible cursor still; graphics::HeldCursor stands in for it.
    SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_CURSOR_VISIBLE, xwayland ? "0" : "1");
    float x = 0.0F, y = 0.0F;
    SDL_GetMouseState(&x, &y);
    const graphics::SurfaceCommits::Hold commits = graphics::WindowSurfaceCommits().ForCommit();
    if (!SDL_SetWindowRelativeMouseMode(window, true)) return;
    // SDL drops a held pointer's positions without this.
    const char* const driver = SDL_GetCurrentVideoDriver();
    if (driver != nullptr && std::strcmp(driver, "wayland") == 0) SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_WARP_MOTION, "1");
    HoldCrossings(window);
    window_ = window;
    anchor_ = WindowPoint{x, y};
    motion_.Begin();
}

void OutsideLock::Pin() {
    // Without keyboard focus relative mode is suspended, and a warp would move the real pointer.
    if (window_ == nullptr || SDL_GetKeyboardFocus() != window_) return;
    // Each warp comes back as an event, so one where the pointer already is would wake every poll.
    float x = 0.0F, y = 0.0F;
    SDL_GetMouseState(&x, &y);
    if (x != anchor_.x || y != anchor_.y) SDL_WarpMouseInWindow(window_, anchor_.x, anchor_.y);
}

void OutsideLock::Release() {
    if (window_ == nullptr) return;
    const graphics::SurfaceCommits::Hold commits = graphics::WindowSurfaceCommits().ForCommit();
    SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_WARP_MOTION, "0");
    Pin();
    ReleaseCrossings();
    SDL_SetWindowRelativeMouseMode(window_, false);
    window_ = nullptr;
}

SDL_Cursor* SdlCursorCache::Build(const CursorImagePtr& image) {
    for (Custom& custom : custom_) {
        if (custom.image == image) return custom.cursor;
    }
    const std::uint64_t digest = Digest(*image);
    for (Custom& custom : custom_) {
        if (custom.digest == digest && SamePicture(*custom.image, *image)) {
            custom.image = image;
            return custom.cursor;
        }
    }
    const std::size_t bytes = static_cast<std::size_t>(image->width) * image->height * 4;
    if (image->width == 0 || image->height == 0 || image->rgba.size() < bytes) return nullptr;
    SDL_Surface* surface = SurfaceOf(*image);
    if (surface == nullptr) return nullptr;
    SDL_Cursor* cursor = SDL_CreateColorCursor(surface, static_cast<int>(image->hot_x), static_cast<int>(image->hot_y));
    SDL_DestroySurface(surface);
    if (cursor == nullptr) return nullptr;
    if (custom_.size() >= kCustomLimit) {
        const auto evicted = std::find_if(custom_.begin(), custom_.end(),
                                          [this](const Custom& custom) { return custom.cursor != in_use_; });
        if (evicted != custom_.end()) {
            SDL_DestroyCursor(evicted->cursor);
            custom_.erase(evicted);
        }
    }
    custom_.push_back(Custom{image, digest, cursor});
    return cursor;
}

WindowSize SdlMouse::Size() {
    int width = 0, height = 0;
    if (!SDL_GetWindowSize(window_, &width, &height)) return {};
    return WindowSize{static_cast<float>(width), static_cast<float>(height)};
}

MouseSense SdlMouse::Sense() {
    float x = 0.0F, y = 0.0F;
    SDL_GetMouseState(&x, &y);
    return MouseSense{WindowPoint{x, y}, Size(), SDL_GetMouseFocus() == window_};
}

// SDL warps the pointer to its own copy of it when relative mode ends, focus loss included. In relative mode a warp
// only writes that copy; without keyboard focus it would move the real pointer.
bool SdlMouse::Hold(WindowPoint at) {
    if (!relative_ || SDL_GetKeyboardFocus() != window_) return true;
    if (landing_) return Land(at);
    if (SDL_GetWindowRelativeMouseMode(window_)) SDL_WarpMouseInWindow(window_, at.x, at.y);
    return true;
}

bool SdlMouse::Unlocking() const {
    return wayland_ && unlocked_ns_ != 0 && SDL_GetTicksNS() - unlocked_ns_ < kUnlockLandNs;
}

// Unlocked, a warp moves the real pointer once the old lock has lifted; one that lands on it is dropped.
bool SdlMouse::Land(WindowPoint at) {
    const graphics::SurfaceCommits::Hold commits = graphics::WindowSurfaceCommits().ForCommit();
    if (Unlocking()) {
        SDL_WarpMouseInWindow(window_, at.x, at.y);
        return true;
    }
    // A lock waits for the frames the compositor holds back, and the pointer keeps moving until it takes hold.
    // With none left in flight, and none presented while this holds the commits, it takes hold with the warp.
    graphics::WindowSurfaceCommits().Settle(kSettleNs);
    SDL_WarpMouseInWindow(window_, at.x, at.y);
    landing_ = false;
    if (SDL_SetWindowRelativeMouseMode(window_, true)) return true;
    relative_ = false;
    centered_ = false;
    SDL_SetWindowMouseGrab(window_, false);
    return false;
}

bool SdlMouse::Apply(const MouseOrder& order) {
    // Otherwise repeated centre warps under a hidden cursor make SDL take relative mode over.
    SDL_SetHint(SDL_HINT_MOUSE_EMULATE_WARP_WITH_RELATIVE, "0");
    SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_CURSOR_VISIBLE,
                order.relative && (order.cursor != CursorShape::kHidden || Veils(order)) ? "1" : "0");
    if (!ApplyMode(order)) return false;
    ApplyCursor(order);
    return true;
}

bool SdlMouse::ApplyMode(const MouseOrder& order) {
    const bool entering = order.relative && !relative_;
    const bool leaving = !order.relative && relative_;
    const bool recentring = order.relative && order.center && (!centered_ || order.recentre);
    if (!entering && !leaving && !recentring) {
        centered_ = order.relative && order.center;
        return true;
    }
    // Warps commit the window surface on Wayland, SDL's own too when relative mode ends.
    const graphics::SurfaceCommits::Hold commits = graphics::WindowSurfaceCommits().ForCommit();
    if (entering) {
        if (wayland_ && order.anchor) SDL_WarpMouseInWindow(window_, order.anchor->x, order.anchor->y);
        SDL_SetWindowMouseGrab(window_, true);
        // XWayland turns a warp under a grab into a pointer lock, which a nested compositor such as gamescope
        // needs to hold its host pointer. Centred locks get theirs from the centre warp below.
        if (xwayland_ && !order.center && order.anchor) {
            SDL_WarpMouseInWindow(window_, order.anchor->x, order.anchor->y);
        }
    }
    if (recentring) {
        const WindowSize size = Size();
        SDL_WarpMouseInWindow(window_, size.width / 2.0F, size.height / 2.0F);
        if (relative_ && !landing_) {
            SDL_SetWindowRelativeMouseMode(window_, false);
            // Only a lock moving to the centre waits; repeats and resizes lock again at once.
            if (wayland_ && !centered_) {
                unlocked_ns_ = SDL_GetTicksNS();
                landing_ = true;
            } else if (!SDL_SetWindowRelativeMouseMode(window_, true)) {
                relative_ = false;
                centered_ = false;
                SDL_SetWindowMouseGrab(window_, false);
                return false;
            }
        }
    }
    centered_ = order.relative && order.center;
    if (leaving) {
        if (order.restore) SDL_WarpMouseInWindow(window_, order.restore->x, order.restore->y);
        SDL_SetWindowMouseGrab(window_, false);
    }
    if (order.relative != relative_) {
        if (order.relative && order.center && wayland_) {
            landing_ = true;
        } else if (!order.relative && std::exchange(landing_, false)) {
            // Relative mode is already off.
        } else {
            if (!SDL_SetWindowRelativeMouseMode(window_, order.relative) && order.relative) {
                SDL_SetWindowMouseGrab(window_, false);
                centered_ = false;
                return false;
            }
            if (!order.relative) unlocked_ns_ = SDL_GetTicksNS();
        }
        relative_ = order.relative;
    }
    if (leaving && order.restore && order.announce_restore) {
        SDL_Event motion{};
        motion.type = SDL_EVENT_MOUSE_MOTION;
        motion.motion.windowID = SDL_GetWindowID(window_);
        motion.motion.x = order.restore->x;
        motion.motion.y = order.restore->y;
        motion.motion.state = SDL_GetMouseState(nullptr, nullptr);
        SDL_PushEvent(&motion);
    }
    return true;
}

void SdlMouse::ApplyCursor(const MouseOrder& order) {
    const bool veils = Veils(order);
    if (order.cursor == CursorShape::kHidden && !veils) {
        SDL_HideCursor();
        return;
    }
    SDL_Cursor* cursor =
        veils ? cursors_.Resolve(CursorShape::kCustom, Veil()) : cursors_.Resolve(order.cursor, order.image);
    if (cursor != nullptr && cursor != shown_ && SDL_SetCursor(cursor)) shown_ = cursor;
    SDL_ShowCursor();
}

}
