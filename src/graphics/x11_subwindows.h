// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_GRAPHICS_X11_SUBWINDOWS_H_
#define NIGHTCAP_GRAPHICS_X11_SUBWINDOWS_H_

#include "nightcap/graphics/view_surfaces.h"

namespace nightcap::graphics {

// Each surface is an X11 window inside the SDL window, and paints are kept by the X server as the windows' backgrounds,
// so it redraws what gets uncovered by itself.
class X11Subwindows final : public ViewSurfaces {
public:
    struct Child;
    struct Impl;

    // Null unless SDL runs on X11.
    static std::unique_ptr<X11Subwindows> Open(SDL_Window* window, bool opaque);
    static bool MustCut(SDL_Window* window);
    explicit X11Subwindows(std::unique_ptr<Impl> impl);
    ~X11Subwindows() override;

    VulkanSwapchain::SurfaceTarget Target(ViewSurfaces::Child& child) const override;
    ViewSurfaces::Child* Add() override;
    void Remove(ViewSurfaces::Child* child) override;
    void Place(ViewSurfaces::Child& child, int x, int y, int width, int height, LastPicture last) override;
    std::vector<const ViewSurfaces::Child*> Over() const override;
    void Stack(const std::vector<ViewSurfaces::Child*>& over) override;
    void Refresh(bool wanted = false) override;
    PaintResult Paint(const std::uint32_t* pixels, int width, int height, std::size_t stride, const Damage& damage,
                      bool opaque) override;
    PaintResult PaintChild(ViewSurfaces::Child& child, const std::uint32_t* pixels, int width, int height,
                           std::size_t stride, const Damage& damage, bool opaque) override;
    bool Cut() override;

private:
    std::unique_ptr<Impl> impl_;
};

}  // namespace nightcap::graphics

#endif
