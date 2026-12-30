// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#version 450
layout(location = 0) in ivec4 box;   // x, y, width, height in the view
layout(location = 1) in ivec4 from;  // origin, last
layout(location = 2) in float opacity;
layout(push_constant) uniform View { vec2 size; } view;
layout(location = 0) flat out ivec4 texels;
layout(location = 1) flat out float strength;
void main() {
  vec2 corner = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
  gl_Position = vec4((vec2(box.xy) + corner * vec2(box.zw)) / view.size * 2.0 - 1.0, 0.0, 1.0);
  texels = from;
  strength = opacity;
}
