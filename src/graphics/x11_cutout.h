// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_GRAPHICS_X11_CUTOUT_H_
#define NIGHTCAP_GRAPHICS_X11_CUTOUT_H_

#include <atomic>
#include <chrono>
#include <cstdint>
#include <span>
#include <vector>

#include "x11_client.h"

namespace nightcap::graphics {

// Without a compositor, a window's clear parts show as black. This cuts the window down to what its pictures draw.
class X11Cutout {
public:
    using Clock = std::chrono::steady_clock;

    // Without a drawable, all of it is drawn.
    struct Part {
        x11::Id drawable = 0;
        int x = 0, y = 0, width = 0, height = 0;
    };

    static bool Needs(const x11::Xlib& xlib, void* display, const x11::Attributes& window);

    // Nothing of the window shows until its first picture.
    X11Cutout(const x11::Xlib& xlib, void* display, x11::Id window);

    void Changed() { changed_.store(Clock::now().time_since_epoch().count(), std::memory_order_release); }
    // The server shows a picture some time after it was presented, so the parts are read again for a while.
    bool Due(Clock::time_point now) const;
    bool Settled() const { return changed_.load(std::memory_order_acquire) <= settled_; }
    void Cut(std::span<const Part> parts, Clock::time_point now);

private:
    struct Rectangle {
        short x, y;
        unsigned short width, height;
        bool operator==(const Rectangle&) const = default;
    };

    bool Mark(const Part& part, int width, int height);
    void Apply(std::vector<Rectangle> shown);

    const x11::Xlib& x_;
    void* display_;
    x11::Id window_;
    std::atomic<Clock::rep> changed_{0};
    Clock::rep settled_ = 0;
    Clock::time_point read_{};
    int failures_ = 0;
    std::vector<std::uint8_t> drawn_;
    std::vector<Rectangle> shown_;
};

}  // namespace nightcap::graphics

#endif
