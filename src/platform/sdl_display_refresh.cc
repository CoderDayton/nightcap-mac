// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/platform/display_refresh.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace nightcap::platform {
namespace {

constexpr float kDuplicateToleranceHz = 0.01f;

bool IsUsableRate(float rate_hz) { return std::isfinite(rate_hz) && rate_hz > 0.0f; }

}  // namespace

DisplayRefreshCapabilities NormalizeDisplayRefreshCapabilities(float current_hz, std::vector<float> supported_hz) {
  DisplayRefreshCapabilities result;
  if (!IsUsableRate(current_hz)) return result;
  result.current_hz = current_hz;
  std::erase_if(supported_hz, [](float rate_hz) { return !IsUsableRate(rate_hz); });
  supported_hz.push_back(current_hz);
  std::sort(supported_hz.begin(), supported_hz.end());
  for (const float rate_hz : supported_hz) {
    if (result.supported_hz.empty() || std::fabs(result.supported_hz.back() - rate_hz) > kDuplicateToleranceHz) {
      result.supported_hz.push_back(rate_hz);
    }
  }
  return result;
}

DisplayRefreshCapabilities QuerySdlDisplayRefreshCapabilities(std::uint32_t display_id) {
  if (display_id == 0) return {};
  const SDL_DisplayMode* current_mode = SDL_GetCurrentDisplayMode(display_id);
  if (current_mode == nullptr) return {};

  std::vector<float> supported_hz;
  int mode_count = 0;
  if (SDL_DisplayMode** modes = SDL_GetFullscreenDisplayModes(display_id, &mode_count); modes != nullptr) {
    supported_hz.reserve(mode_count > 0 ? static_cast<std::size_t>(mode_count) : 0);
    for (int index = 0; index < mode_count; ++index) {
      if (modes[index] != nullptr) supported_hz.push_back(modes[index]->refresh_rate);
    }
    SDL_free(modes);
  }
  return NormalizeDisplayRefreshCapabilities(current_mode->refresh_rate, std::move(supported_hz));
}

DisplayRefreshCapabilities QuerySdlDisplayRefreshCapabilities(SDL_Window* window) {
  return window != nullptr ? QuerySdlDisplayRefreshCapabilities(SDL_GetDisplayForWindow(window))
                           : DisplayRefreshCapabilities{};
}

}  // namespace nightcap::platform
