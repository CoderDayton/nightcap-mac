// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>

namespace nightcap::graphics {
class TextureOverrides;
}

namespace nightcap::darwin {

void set_gl_texture_overrides(std::shared_ptr<graphics::TextureOverrides> overrides);

// Texture overrides on the OpenGL path. With overrides on, the load returns true and
// gl_texture_hook names the replacement for each texture entry point it wraps.
bool load_gl_texture_hooks(void* (*lookup)(const char* name));
void* gl_texture_hook(const char* name);
void gl_texture_overrides_new_frame();

}
