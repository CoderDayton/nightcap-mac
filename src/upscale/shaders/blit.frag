// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#version 450

// Robust contrast-adaptive sharpening (RCAS) for normalized
// SDR color, using a five-tap cross neighborhood.
//
// Sharpness:
//   0.0 = disabled
//   1.0 = maximum strength

layout(constant_id = 0) const float kSharpness = 0.0;

layout(binding = 0) uniform sampler2D upscaled;

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;

const float kLobeLimit = -0.1875;
const float kEpsilon = 1.0e-5;
const bool kDenoise = true;

float Max3(vec3 v) {
  return max(v.r, max(v.g, v.b));
}

float Luma(vec3 v) {
  return dot(v, vec3(0.25, 0.5, 0.25));
}

vec3 At(ivec2 at, ivec2 size) {
  return clamp(
    texelFetch(
      upscaled,
      clamp(at, ivec2(0), size - 1),
      0
    ).rgb,
    0.0,
    1.0
  );
}

void main() {
  const float strength = clamp(kSharpness, 0.0, 1.0);

  // Preserve the original sampling behavior when disabled.
  if (strength <= 0.0) {
    color = vec4(textureLod(upscaled, uv, 0.0).rgb, 1.0);
    return;
  }

  const ivec2 size = textureSize(upscaled, 0);
  const ivec2 p = ivec2(uv * vec2(size));

  // Five-tap cross neighborhood:
  //
  //     b
  //   d e f
  //     h

  const vec3 b = At(p + ivec2( 0, -1), size);
  const vec3 d = At(p + ivec2(-1,  0), size);
  const vec3 e = At(p, size);
  const vec3 f = At(p + ivec2( 1,  0), size);
  const vec3 h = At(p + ivec2( 0,  1), size);

  const vec3 sum = (b + d) + (f + h);

  // Extrema of the four surrounding texels.
  const vec3 lo = min(min(b, d), min(f, h));
  const vec3 hi = max(max(b, d), max(f, h));

  // Center-aware clipping limits prevent excessive signal
  // excursions toward either end of the normalized range.
  const vec3 lower =
    -min(lo, e) / max(4.0 * hi, kEpsilon);

  const vec3 upper =
    -(1.0 - max(hi, e)) /
    max(4.0 * (1.0 - lo), kEpsilon);

  // A shared RGB coefficient limits clipping across all
  // channels and keeps the normalization denominator >= 0.25.
  float lobe = clamp(
    Max3(max(lower, upper)),
    kLobeLimit,
    0.0
  ) * strength;

  // Attenuate sharpening in potentially noisy neighborhoods.
  // Compile-time option; requires no host-side configuration.
  if (kDenoise) {
    const float bl = Luma(b);
    const float dl = Luma(d);
    const float el = Luma(e);
    const float fl = Luma(f);
    const float hl = Luma(h);

    const float minL = min(
      el, min(min(bl, dl), min(fl, hl))
    );

    const float maxL = max(
      el, max(max(bl, dl), max(fl, hl))
    );

    const float deviation =
      abs(0.25 * ((bl + dl) + (fl + hl)) - el);

    const float noise = clamp(
      deviation / max(maxL - minL, kEpsilon),
      0.0,
      1.0
    );

    lobe *= 1.0 - 0.5 * noise;
  }

  // Resolve the sharpening kernel with a shared reciprocal.
  const float rcp = 1.0 / (1.0 + 4.0 * lobe);
  const vec3 result = (e + lobe * sum) * rcp;

  // Protect against floating-point excursions and preserve
  // the original opaque compositor output.
  color = vec4(clamp(result, 0.0, 1.0), 1.0);
}