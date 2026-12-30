// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#version 450
layout(set = 0, binding = 0) uniform sampler2D overlay;
layout(push_constant) uniform Layer { ivec2 origin; ivec2 last; float opacity; } push;
layout(location = 0) out vec4 color;
void main() {
  color = texelFetch(overlay, min(ivec2(gl_FragCoord.xy) - push.origin, push.last), 0);
  color.a *= push.opacity;
}
