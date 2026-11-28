// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#version 450

layout(location = 0) out vec2 uv;

// One triangle over the viewport. The Metal layer flips the viewport, so
// clip-space y points up and uv row 0 is the top.
void main() {
  const vec2 corner = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
  uv = vec2(corner.x, 1.0 - corner.y);
  gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
}
