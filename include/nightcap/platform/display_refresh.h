// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_PLATFORM_DISPLAY_REFRESH_H_
#define NIGHTCAP_PLATFORM_DISPLAY_REFRESH_H_

#include <cstdint>
#include <vector>

struct SDL_Window;

namespace nightcap::platform {

struct DisplayRefreshCapabilities {
  float current_hz = 0.0f;
  std::vector<float> supported_hz;

  bool valid() const { return current_hz > 0.0f; }
};

// SDL requires these on the thread that owns the video subsystem.
DisplayRefreshCapabilities QuerySdlDisplayRefreshCapabilities(SDL_Window* window);
DisplayRefreshCapabilities QuerySdlDisplayRefreshCapabilities(std::uint32_t display_id);

// Drops unusable rates, adds the current one, sorts and removes near-duplicates.
DisplayRefreshCapabilities NormalizeDisplayRefreshCapabilities(float current_hz, std::vector<float> supported_hz);

}  // namespace nightcap::platform

#endif  // NIGHTCAP_PLATFORM_DISPLAY_REFRESH_H_
