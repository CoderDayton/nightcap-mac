// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "window/creation_policy.h"

namespace nightcap::window {

SDL_WindowFlags ApplyHighPixelDensityWindowFlag(SDL_WindowFlags flags,
                                                bool high_dpi) {
  if (high_dpi) {
    return flags | SDL_WINDOW_HIGH_PIXEL_DENSITY;
  }
  return flags & ~SDL_WINDOW_HIGH_PIXEL_DENSITY;
}

bool DirectVulkanWindowRequiresInitialSync(std::string_view video_driver) {
  return video_driver == "wayland";
}

}  // namespace nightcap::window
