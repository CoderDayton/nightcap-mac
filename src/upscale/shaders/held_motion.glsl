// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Which motion explains a pixel, for SGSR 2 and FSR 3.1: the camera's (a
// still world) or none on screen (held by the camera, such as the player's
// character). The includer declares `sampler2D PreviousDepth`, last frame's
// conventional depth, and defines `float PreviousLuma(vec2 at)`, last frame's
// ToneLuma at `at` in render pixels (texel centres at + 0.5), and `vec2
// PreviousRange(vec2 at)`, the least and most of the four texels around it.

// Relative distance two depths may differ by and still be one surface.
const float kSlack = 0.05;
// Mean tone-mapped luma difference of a patch above which neither motion
// explains the pixel; its history is gone at twice this.
const float kMaxError = 0.08;
// The same outside last frame's range, which must agree: the difference alone
// counts the jitter on a hard edge, the range alone drops too much beside
// what moved. Tuned with upscale-bench --walker and --quality.
const float kMaxOutside = 0.03;
const ivec2 kCross[5] = ivec2[5](ivec2(0, 0), ivec2(0, -1), ivec2(-1, 0), ivec2(1, 0), ivec2(0, 1));

// How surely last frame held a different surface where this pixel's was,
// 0 to 1. With reverse-Z, z = 1 - depth is proportional to 1 / distance, so
// a relative difference in z is the relative difference in distance. The
// expected z must lie within the 2x2 texels around `uv` (the footprint the
// history is read from), widened by kSlack; at 2 kSlack outside it is 1.
float DepthMismatch(vec2 uv, float expected)
{
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) return 1.0;
    vec4 z = vec4(1.0) - textureGather(PreviousDepth, uv, 0);
    float lo = min(min(z.x, z.y), min(z.z, z.w)) * (1.0 - kSlack);
    float hi = max(max(z.x, z.y), max(z.z, z.w)) * (1.0 + kSlack);
    float outside = max(max(lo - expected, expected - hi), 0.0);
    return clamp(outside / max(expected * kSlack, 1.0e-7), 0.0, 1.0);
}

// The colour over (its largest channel + exposure), as luma.
float ToneLuma(vec3 rgb, float exposure)
{
    rgb /= max(max(rgb.r, rgb.g), rgb.b) + exposure;
    return 0.25 * (rgb.r + 2.0 * rgb.g + rgb.b);
}

// Weighted mean luma difference of the cross patch against last frame at `at`.
float PatchError(vec2 at, float lumas[5], float weights[5], float total)
{
    float sum = 0.0;
    for (int i = 0; i < 5; ++i) sum += weights[i] * abs(lumas[i] - PreviousLuma(at + vec2(kCross[i])));
    return sum / total;
}

// The same against the range of last frame's texels, not their blend: a hard
// edge the jitter snapped to the next pixel is no difference.
float PatchOutside(vec2 at, float lumas[5], float weights[5], float total)
{
    float sum = 0.0;
    for (int i = 0; i < 5; ++i)
    {
        vec2 range = PreviousRange(at + vec2(kCross[i]));
        sum += weights[i] * max(max(range.x - lumas[i], lumas[i] - range.y), 0.0);
    }
    return sum / total;
}

struct HeldMotion
{
    // The pixel takes no on-screen motion.
    bool held;
    // How much history to drop, 0 to 1, of which `fromColour` for a patch
    // neither motion explains.
    float mismatch;
    float fromColour;
};

// `lumas` and `zs` are ToneLuma and 1 - depth over kCross, edge-clamped;
// `previousUV` is where the camera's motion puts the pixel last frame and
// `expectedZ` its reverse-Z there. The second motion is taken only on a
// clearly better patch match and a matching depth.
HeldMotion ChooseMotionFrom(float lumas[5], float zs[5], ivec2 pixel, uvec2 renderSize, vec2 previousUV,
                            float expectedZ, vec2 jitter, vec2 previousJitter)
{
    vec2 texel = 1.0 / vec2(renderSize);
    float centreZ = zs[0];
    float weights[5];
    float total = 0.0;
    // Neighbours on another surface than the centre's take no part.
    for (int i = 0; i < 5; ++i)
    {
        weights[i] = 1.0 - clamp(abs(zs[i] - centreZ) / max(centreZ * kSlack, 1.0e-7) - 1.0, 0.0, 1.0);
        total += weights[i];
    }
    // Each frame's texels are offset by its own jitter.
    vec2 drift = previousJitter - jitter;
    vec2 moved = previousUV * vec2(renderSize) + drift;
    vec2 kept = vec2(pixel) + 0.5 + drift;
    float movedError = PatchError(moved, lumas, weights, total);
    float keptError = PatchError(kept, lumas, weights, total);
    float keptMismatch = DepthMismatch(kept * texel, centreZ);
    HeldMotion out_;
    out_.held = keptMismatch < 0.5 && keptError <= kMaxError && keptError <= 0.5 * movedError &&
                movedError - keptError >= 0.01;
    out_.mismatch = out_.held ? keptMismatch : DepthMismatch(moved * texel, expectedZ);
    // Fewer taps on the centre's surface make the error less sure.
    float outside = PatchOutside(out_.held ? kept : moved, lumas, weights, total);
    float over = min(outside / kMaxOutside, (out_.held ? keptError : movedError) / kMaxError);
    out_.fromColour = clamp(over - 1.0, 0.0, 1.0) * (total / 5.0);
    out_.mismatch = max(out_.mismatch, out_.fromColour);
    return out_;
}

// ChooseMotionFrom with its patch read from the scene's textures.
HeldMotion ChooseMotion(sampler2D color, sampler2D depth, ivec2 pixel, uvec2 renderSize, float centreLuma,
                        vec2 previousUV, float expectedZ, vec2 jitter, vec2 previousJitter, float exposure)
{
    ivec2 last = ivec2(renderSize) - 1;
    float lumas[5];
    float zs[5];
    for (int i = 0; i < 5; ++i)
    {
        ivec2 at = clamp(pixel + kCross[i], ivec2(0), last);
        lumas[i] = i == 0 ? centreLuma : ToneLuma(texelFetch(color, at, 0).rgb, exposure);
        zs[i] = 1.0 - texelFetch(depth, at, 0).r;
    }
    return ChooseMotionFrom(lumas, zs, pixel, renderSize, previousUV, expectedZ, jitter, previousJitter);
}
