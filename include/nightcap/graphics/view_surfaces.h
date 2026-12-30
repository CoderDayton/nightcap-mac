// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_GRAPHICS_VIEW_SURFACES_H_
#define NIGHTCAP_GRAPHICS_VIEW_SURFACES_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "nightcap/graphics/damage.h"
#include "nightcap/graphics/surface_commits.h"
#include "nightcap/graphics/vulkan_swapchain.h"

struct SDL_Window;

namespace nightcap::graphics {

// Surfaces placed inside an SDL window, one for each view that presents on its own. Pointer input passes through them
// to the window. Not thread-safe: callers serialise.
class ViewSurfaces {
public:
    struct Child {
        SurfacePixels presented;
        // What Vulkan draws on it has no clear parts.
        bool opaque = false;
    };
    // At a new size a child's last picture shows until its next present: scaled evenly to fill it, or at its own size,
    // cut off where it is larger. X11 always keeps the size.
    enum class LastPicture { kFills, kKeepsSize };

    // Null where the window system has none. What isn't painted is clear unless `opaque`.
    static std::unique_ptr<ViewSurfaces> Open(SDL_Window* window, bool opaque = true);
    // True where the window system shows a window's clear parts as black, so it has to be cut to its picture.
    static bool MustCut(SDL_Window* window);
    ViewSurfaces() = default;
    virtual ~ViewSurfaces() = default;
    ViewSurfaces(const ViewSurfaces&) = delete;
    ViewSurfaces& operator=(const ViewSurfaces&) = delete;

    virtual VulkanSwapchain::SurfaceTarget Target(Child& child) const = 0;

    // Placed with `Place` before its first present. Null if the window system refused.
    virtual Child* Add() = 0;
    // Only after the Vulkan surface made on it is gone.
    virtual void Remove(Child* child) = 0;
    // In points from the window's top-left. The position shows from the next `Refresh`.
    virtual void Place(Child& child, int x, int y, int width, int height, LastPicture last) = 0;
    virtual std::vector<const Child*> Over() const = 0;
    // Shows `over`, bottom first, above the window's surface and takes every other child off the screen. Applies from
    // the next `Refresh`.
    virtual void Stack(const std::vector<Child*>& over) = 0;
    virtual void Refresh(bool wanted = false) = 0;
    // Shows premultiplied ARGB pixels, rows `stride` bytes apart, on the window's own surface under the children; alpha
    // counts unless `opaque`. Sized in the window's pixels. `damage` is what changed since the last paint that was
    // shown.
    virtual PaintResult Paint(const std::uint32_t* pixels, int width, int height, std::size_t stride,
                              const Damage& damage, bool opaque) = 0;
    // The same on a child no Vulkan surface is made on.
    virtual PaintResult PaintChild(Child& child, const std::uint32_t* pixels, int width, int height, std::size_t stride,
                                   const Damage& damage, bool opaque) = 0;
    // Cuts the window to what shows in it, where it must be. True while it has to be called again.
    virtual bool Cut() { return false; }
};

}

#endif
