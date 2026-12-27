// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_GRAPHICS_WAYLAND_SUBSURFACES_H_
#define NIGHTCAP_GRAPHICS_WAYLAND_SUBSURFACES_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "nightcap/graphics/damage.h"
#include "nightcap/graphics/surface_commits.h"

struct SDL_Window;

namespace nightcap::graphics {

struct PicturePart {
    double x, y, width, height;
    friend bool operator==(const PicturePart&, const PicturePart&) = default;
};
// The middle of a picture that fills a `width` by `height` view when scaled evenly.
PicturePart PartToFill(SurfacePixels picture, int width, int height);
// What a picture shows of itself in a `width` by `height` view without being scaled, from its top left. `scale` is
// pixels for each point.
struct KeptPicture {
    PicturePart part;
    int width, height;
    friend bool operator==(const KeptPicture&, const KeptPicture&) = default;
};
KeptPicture PartToKeep(SurfacePixels picture, int width, int height, double scale);

// Surfaces placed inside an SDL window on Wayland, one for each view that presents on its own. Pointer input passes
// through them to the window. While a window has them, its own surface shows a plain fill so they stay mapped.
// Not thread-safe: callers serialise.
class WaylandSubsurfaces {
public:
    struct Child;
    struct Impl;

    // Null unless SDL runs on Wayland and the compositor offers subsurfaces. The plain fill is clear unless `opaque`.
    static std::unique_ptr<WaylandSubsurfaces> Open(SDL_Window* window, bool opaque = true);
    explicit WaylandSubsurfaces(std::unique_ptr<Impl> impl);
    ~WaylandSubsurfaces();
    WaylandSubsurfaces(const WaylandSubsurfaces&) = delete;
    WaylandSubsurfaces& operator=(const WaylandSubsurfaces&) = delete;

    void* display() const;
    static void* surface(const Child& child);
    // For whoever presents on `surface` to fill in; without it a new size shows from the next present.
    static SurfacePixels* presented(Child& child);

    // Placed with `Place` before its first present. Null if the compositor refused.
    Child* Add();
    // Only after the Vulkan surface made on it is gone.
    void Remove(Child* child);
    // In points from the window's top-left. The position shows from the next `Refresh`. At a new size the last picture
    // shows until the child's next present: scaled evenly to fill it, or at its own size, cut off where it is larger.
    enum class LastPicture { kFills, kKeepsSize };
    void Place(Child& child, int x, int y, int width, int height, LastPicture last);
    // The children shown over the window's own surface, bottom first.
    std::vector<const Child*> Over() const;
    // Shows `over`, bottom first, above the window's surface and takes every other child off the screen. Those keep
    // their buffers, so they show again without a new present. Applies from the next `Refresh`.
    void Stack(const std::vector<Child*>& over);
    // Commits the window's surface when a placement changed or the window was resized, or always with `wanted`.
    // SDL holds back an interactive resize until that surface's frame callback, so it must commit when asked.
    void Refresh(bool wanted = false);
    // Shows premultiplied ARGB pixels, rows `stride` bytes apart, on the window's own surface under the children; alpha
    // counts unless `opaque`. Sized in the window's pixels; a later resize cuts them off or repeats their edge until
    // the next paint. `damage` is what changed since the last paint that was shown.
    PaintResult Paint(const std::uint32_t* pixels, int width, int height, std::size_t stride, const Damage& damage,
                      bool opaque);
    // The same on a child no Vulkan surface is made on, scaled to the size it was placed at.
    PaintResult PaintChild(Child& child, const std::uint32_t* pixels, int width, int height, std::size_t stride,
                           const Damage& damage, bool opaque);

private:
    std::unique_ptr<Impl> impl_;
};

}

#endif
