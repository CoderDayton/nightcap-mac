// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <vector>

struct SDL_Window;

namespace nightcap::platform {

struct DisplayRefreshCapabilities {
    float current_hz = 0.0f;
    std::vector<float> supported_hz;

    bool valid() const { return current_hz > 0.0f; }
};

DisplayRefreshCapabilities NormalizeDisplayRefreshCapabilities(float current_hz, std::vector<float> supported_hz);

DisplayRefreshCapabilities QuerySdlDisplayRefreshCapabilities(std::uint32_t display_id);
DisplayRefreshCapabilities QuerySdlDisplayRefreshCapabilities(SDL_Window* window);

}
