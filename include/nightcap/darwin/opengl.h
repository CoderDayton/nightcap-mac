// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <string_view>

#include "nightcap/loader/host_library.h"

namespace nightcap::darwin {

inline constexpr std::string_view kOpenGLInstallName = "/System/Library/Frameworks/OpenGL.framework/Versions/A/OpenGL";

// Each gl function forwards to the host driver once bind_opengl has run for a
// current context; until then it returns 0.
loader::HostLibrary make_opengl();

// Points every gl function at lookup(name), or at the zero-returning default.
void bind_opengl(void* (*lookup)(const char* name));

}
