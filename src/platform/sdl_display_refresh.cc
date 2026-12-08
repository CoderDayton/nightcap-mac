// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/platform/display_refresh.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace nightcap::platform {
namespace {

constexpr float kSameRateHz = 0.01F;

bool Usable(float hz) { return std::isfinite(hz) && hz > 0.0F; }

}

DisplayRefreshCapabilities NormalizeDisplayRefreshCapabilities(float current_hz, std::vector<float> supported_hz) {
    DisplayRefreshCapabilities out;
    if (!Usable(current_hz)) return out;
    std::erase_if(supported_hz, [](float hz) { return !Usable(hz); });
    supported_hz.push_back(current_hz);
    std::ranges::sort(supported_hz);
    for (const float hz : supported_hz) {
        if (out.supported_hz.empty() || hz - out.supported_hz.back() > kSameRateHz) out.supported_hz.push_back(hz);
    }
    out.current_hz = current_hz;
    return out;
}

DisplayRefreshCapabilities QuerySdlDisplayRefreshCapabilities(std::uint32_t display_id) {
    if (display_id == 0) return {};
    const SDL_DisplayMode* current = SDL_GetCurrentDisplayMode(display_id);
    if (current == nullptr) return {};
    std::vector<float> rates;
    int count = 0;
    if (SDL_DisplayMode** modes = SDL_GetFullscreenDisplayModes(display_id, &count)) {
        for (int i = 0; i < count; ++i) {
            if (modes[i] != nullptr) rates.push_back(modes[i]->refresh_rate);
        }
        SDL_free(modes);
    }
    return NormalizeDisplayRefreshCapabilities(current->refresh_rate, std::move(rates));
}

DisplayRefreshCapabilities QuerySdlDisplayRefreshCapabilities(SDL_Window* window) {
    return window != nullptr ? QuerySdlDisplayRefreshCapabilities(SDL_GetDisplayForWindow(window))
                             : DisplayRefreshCapabilities{};
}

}
