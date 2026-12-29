// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_GRAPHICS_WAYLAND_SUBSURFACES_H_
#define NIGHTCAP_GRAPHICS_WAYLAND_SUBSURFACES_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "nightcap/graphics/damage.h"
#include "nightcap/graphics/surface_commits.h"
#include "nightcap/graphics/view_surfaces.h"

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
// The part of a view that is inside its window, in points from the view's top left.
struct InsidePart {
    int x, y, width, height;
    friend bool operator==(const InsidePart&, const InsidePart&) = default;
};
// Empty for a view that is inside as a whole. At least a point of each side counts as inside.
std::optional<InsidePart> PartInside(int x, int y, int width, int height, int window_width, int window_height);
KeptPicture CutTo(const KeptPicture& picture, const InsidePart& inside);

// Each surface is a subsurface of the window's. While a window has them, its own surface shows a plain fill so they stay
// mapped.
class WaylandSubsurfaces final : public ViewSurfaces {
public:
    struct Child;
    struct Impl;

    // Null unless SDL runs on Wayland and the compositor offers subsurfaces. The plain fill is clear unless `opaque`.
    static std::unique_ptr<WaylandSubsurfaces> Open(SDL_Window* window, bool opaque = true);
    explicit WaylandSubsurfaces(std::unique_ptr<Impl> impl);
    ~WaylandSubsurfaces() override;

    // Cuts off what sticks out of the window, as macOS does. Compositors only do so for some windows with a frame.
    void CutToWindow();

    // Its `presented` is for the swapchain to fill in; without it a new size shows from the next present.
    VulkanSwapchain::SurfaceTarget Target(ViewSurfaces::Child& child) const override;
    ViewSurfaces::Child* Add() override;
    void Remove(ViewSurfaces::Child* child) override;
    void Place(ViewSurfaces::Child& child, int x, int y, int width, int height, LastPicture last) override;
    std::vector<const ViewSurfaces::Child*> Over() const override;
    // Children taken off the screen keep their buffers, so they show again without a new present.
    void Stack(const std::vector<ViewSurfaces::Child*>& over) override;
    // Commits the window's surface when a placement changed or the window was resized, or always with `wanted`.
    // SDL holds back an interactive resize until that surface's frame callback, so it must commit when asked.
    void Refresh(bool wanted = false) override;
    // A later resize cuts the pixels off or repeats their edge until the next paint.
    PaintResult Paint(const std::uint32_t* pixels, int width, int height, std::size_t stride, const Damage& damage,
                      bool opaque) override;
    // Scaled to the size the child was placed at.
    PaintResult PaintChild(ViewSurfaces::Child& child, const std::uint32_t* pixels, int width, int height,
                           std::size_t stride, const Damage& damage, bool opaque) override;

private:
    std::unique_ptr<Impl> impl_;
};

}

#endif
