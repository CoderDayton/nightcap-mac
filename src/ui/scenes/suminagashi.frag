// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Ink rings floating on water, pulled out of shape by the current.
#version 440
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

float rings(vec2 q, vec2 c, float count) {
    float v = length(q - c) * 6., band = fract(v);
    return smoothstep(.0, .04, band) * smoothstep(.2, .13, band) * step(v, count);
}

vec3 scene(vec2 uv, vec2 p, float a) {
    vec2 q = p;
    q += (vec2(fbm(q * 1.4 + T * .012), fbm(q * 1.4 + vec2(5.2, 1.3) - T * .01)) - .5) * .75;
    q += vec2(sin(q.y * 3. + T * .03), cos(q.x * 2.4 - T * .025)) * .05;
    vec2 c1 = vec2(.32 * a, .58), c2 = vec2(.78 * a, .3);
    float i1 = rings(q, c1, 7.), i2 = rings(q, c2, 5.);
    float ink = max(i1, i2 * (1. - step(length(q - c1) * 6., 7.)));
    vec3 col = mix(hex(0x1d2024), hex(0x25292e), uv.y);
    col = mix(col, hex(0x0c0d0f), ink * .7);
    return mix(col, hex(0x2c3858), step(abs(floor(length(q - c2) * 6.) - 3.), .5) * i2);
}
