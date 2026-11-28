// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#version 450

// Robust contrast-adaptive sharpening (the RCAS of FSR 1 and 2): each pixel
// moves away from its four neighbours by the most that keeps every channel
// inside the neighbours' range, scaled by this. 0 copies.
layout(constant_id = 0) const float kSharpness = 0.0;

layout(binding = 0) uniform sampler2D upscaled;

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;

vec3 At(ivec2 at, ivec2 size) { return clamp(texelFetch(upscaled, clamp(at, ivec2(0), size - 1), 0).rgb, 0.0, 1.0); }

void main() {
  if (kSharpness <= 0.0) {
    color = vec4(textureLod(upscaled, uv, 0.0).rgb, 1.0);
    return;
  }
  const ivec2 size = textureSize(upscaled, 0);
  const ivec2 p = ivec2(uv * vec2(size));
  const vec3 b = At(p + ivec2(0, -1), size);
  const vec3 d = At(p + ivec2(-1, 0), size);
  const vec3 e = At(p, size);
  const vec3 f = At(p + ivec2(1, 0), size);
  const vec3 h = At(p + ivec2(0, 1), size);
  const vec3 lo = min(min(b, d), min(f, h));
  const vec3 hi = max(max(b, d), max(f, h));
  // The lobe w, in (e + w(b + d + f + h)) / (1 + 4w), at which a channel
  // would reach 0 or 1.
  const vec3 to_zero = lo / max(4.0 * hi, 1.0e-5);
  const vec3 to_one = (1.0 - hi) / min(4.0 * lo - 4.0, -1.0e-5);
  const vec3 lobes = max(-to_zero, to_one);
  // -0.1875 is RCAS's limit, short of the -0.25 that would divide by zero.
  const float lobe = max(-0.1875, min(max(lobes.r, max(lobes.g, lobes.b)), 0.0)) * kSharpness;
  color = vec4((lobe * (b + d + f + h) + e) / (4.0 * lobe + 1.0), 1.0);
}
