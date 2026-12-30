// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#version 450
layout(set = 0, binding = 0) uniform sampler2D overlay;
layout(location = 0) flat in ivec4 texels;
layout(location = 1) flat in float strength;
layout(location = 0) out vec4 color;
void main() {
  color = texelFetch(overlay, min(ivec2(gl_FragCoord.xy) - texels.xy, texels.zw), 0);
  color.a *= strength;
}
