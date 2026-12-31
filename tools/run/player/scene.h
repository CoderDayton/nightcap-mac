// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>

#include "nightcap/config/settings.h"

namespace nightcap::run {

// The GPU, upscaler, anti-aliasing, sharpening and bloom the 3D world is drawn with.
void set_up_scene(const config::GraphicsSettings& graphics, const std::filesystem::path& bundle);

}
