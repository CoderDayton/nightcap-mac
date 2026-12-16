// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string_view>

#include "nightcap/config/settings.h"
#include "nightcap/runtime/env.h"
#include "nightcap/runtime/paths.h"

namespace nightcap::run {

// graphics.renderer, unless NIGHTCAP_METAL (or --graphics) is already set. Runs before follow_opengl_flag, which
// then leaves a chosen renderer alone.
void choose_renderer(const runtime::Environment& environment, config::Renderer renderer);
bool follow_opengl_flag(const runtime::Environment& environment, const runtime::Paths& paths);
// With the renderer still automatic, OpenGL when no GPU can run Metal on Vulkan (a CPU renderer doesn't count).
// Runs last.
void fall_back_to_opengl(const runtime::Environment& environment);

}
