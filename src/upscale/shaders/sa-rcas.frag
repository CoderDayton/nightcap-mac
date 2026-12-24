// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#version 450

// SA-RCAS: Structure-Adaptive Robust Contrast-Adaptive Sharpening. Five
// taps, normalized SDR, one pass.
// Sharpness: 0 = original sampling bypass, 1 = maximum.
layout(constant_id = 0) const float kSharpness = 0.0;
layout(binding = 0) uniform sampler2D upscaled;
// The top-left corner of the image that holds the picture, in texels.
layout(push_constant) uniform Region { ivec2 used; } region;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;

const float kEpsilon = 1.0e-5;
const float kLobeLimit = 0.1875;
// How far in luma a pixel may pass its neighbours' range. A halo shows by its
// size, so this holds hard edges and leaves faint texture alone.
const float kOvershoot = 0.015;

float Min3(vec3 v) { return min(v.r, min(v.g, v.b)); }
float Max3(vec3 v) { return max(v.r, max(v.g, v.b)); }
float Luma(vec3 v) { return dot(v, vec3(0.25, 0.5, 0.25)); }

vec3 At(ivec2 p, ivec2 size) {
  return clamp(texelFetch(upscaled,
      clamp(p, ivec2(0), size - 1), 0).rgb, 0.0, 1.0);
}

void main() {
  const float strength = clamp(kSharpness, 0.0, 1.0);
  if (strength <= 0.0) {
    color = vec4(textureLod(upscaled, uv * vec2(region.used) / vec2(textureSize(upscaled, 0)), 0.0).rgb, 1.0);
    return;
  }

  const ivec2 size = region.used;
  const ivec2 p = ivec2(uv * vec2(size));
  const vec3 b = At(p + ivec2( 0, -1), size);
  const vec3 d = At(p + ivec2(-1,  0), size);
  const vec3 e = At(p, size);
  const vec3 f = At(p + ivec2( 1,  0), size);
  const vec3 h = At(p + ivec2( 0,  1), size);
  const vec3 mean = 0.25 * ((b + d) + (f + h));

  // Exact clipping headroom for the original RCAS cross kernel.
  const vec3 lower = e / max(4.0 * mean, vec3(kEpsilon));
  const vec3 upper = (1.0 - e) /
      max(4.0 * (1.0 - mean), vec3(kEpsilon));
  float w = clamp(Min3(min(lower, upper)), 0.0, kLobeLimit)
      * strength;

  const float bl = Luma(b);
  const float dl = Luma(d);
  const float el = Luma(e);
  const float fl = Luma(f);
  const float hl = Luma(h);
  const float lMin = min(el, min(min(bl, dl), min(fl, hl)));
  const float lMax = max(el, max(max(bl, dl), max(fl, hl)));
  const float lRange = lMax - lMin;

  // Original RCAS high-pass noise attenuation.
  const float residual = abs(el - 0.25 * ((bl + dl) + (fl + hl)));
  const float noise = clamp(residual / max(lRange, kEpsilon), 0.0, 1.0);
  w *= 1.0 - 0.5 * noise;

  const vec3 lo = min(e, min(min(b, d), min(f, h)));
  const vec3 hi = max(e, max(max(b, d), max(f, h)));
  const float rgbRange = Max3(hi - lo);

  // Low-contrast gate. Include RGB contrast so genuinely chromatic
  // detail does not disappear merely because its luma is constant.
  const float signal = max(lRange, 0.65 * rgbRange);
  w *= smoothstep(0.007, 0.035, signal);

  // Opposite-pair imbalance detects one-sided edge neighborhoods.
  const vec4 dif = abs(vec4(bl, dl, fl, hl) - el);
  const float total = (dif.x + dif.y) + (dif.z + dif.w);
  const float imbalance = (abs(dif.x - dif.w) +
      abs(dif.y - dif.z)) / max(total, kEpsilon);
  w *= 1.0 - 0.6 * imbalance * smoothstep(0.07, 0.35, lRange);

  // Positive high-pass gain equivalent to the negative RCAS lobe.
  const float fourW = 4.0 * w;
  const vec3 detail = (e - mean) * (fourW / (1.0 - fourW));

  // Mostly luminance sharpening, but recover chromatic structure
  // where RGB contrast is strong relative to luminance contrast.
  const float chromaMix = 0.65 * smoothstep(0.015, 0.09, rgbRange)
      * (1.0 - smoothstep(0.25, 0.85,
          lRange / max(rgbRange, kEpsilon)));
  const float lumaDelta = Luma(detail);
  const vec3 delta = mix(vec3(lumaDelta), detail, chromaMix);

  // Bound the actual RGB correction after mixing, with one shared
  // scale instead of independently clipping active channels.
  const vec3 room = mix(e, 1.0 - e, greaterThan(delta, vec3(0.0)));
  const vec3 limit = mix(vec3(1.0), room / max(abs(delta), vec3(kEpsilon)),
      notEqual(delta, vec3(0.0)));
  const float lumaRoom = (lumaDelta > 0.0 ? lMax - el : el - lMin) + kOvershoot;
  const float scale = clamp(min(Min3(limit), lumaRoom / max(abs(lumaDelta), kEpsilon)), 0.0, 1.0);
  color = vec4(clamp(e + scale * delta, 0.0, 1.0), 1.0);
}
