// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// A low moon behind misty ridges, thin cloud drawn across it.
#version 440
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

vec3 scene(vec2 uv, vec2 p, float a) {
    vec2 moon = vec2(.7 * a, .45);
    float d = length(p - moon);
    vec3 col = mix(hex(0x22252d), hex(0x0d0f14), smoothstep(.2, 1., uv.y));
    col += hex(0x8c8678) * (.28 * exp(-d * 3.) + .16 * exp(-d * 10.));
    vec3 face = hex(0xe6dfce) * (.86 + .14 * fbm((p - moon) * 26. + 4.));
    col = mix(col, face, smoothstep(.06, .056, d));
    for (int i = 0; i < 2; i++) {
        float k = float(i);
        vec2 q = vec2(p.x * (.9 + k * .5) - T * (.006 + k * .004), p.y * (8. + k * 4.) + k * 3.);
        float c = smoothstep(.52, .8, fbm(q + vec2(fbm(q * .6) * .8, 0.)));
        c *= smoothstep(.3, .45, uv.y) * smoothstep(.95, .62, uv.y);
        col = mix(col, mix(hex(0x14161c), hex(0x9a9486), exp(-d * 3.) * .8), c * .75);
    }
    for (int i = 0; i < 3; i++) {
        float k = float(i);
        float y = .4 - k * .1 + (fbm(vec2(p.x * (1.1 + k * .7) + k * 7.3, k * 2.)) - .5) * (.2 + k * .05);
        float mist = exp(-max(uv.y - y, 0.) * (16. - k * 3.)) * step(y, uv.y);
        mist *= .55 + .45 * n(vec2(p.x * 2.2 - T * (.03 + k * .015), k * 5.));
        col = mix(col, hex(0x3a3d45) + hex(0x4a473f) * exp(-abs(p.x - moon.x) * 2.5) * .4, mist * .4);
        col = mix(col, mix(hex(0x2b2e36), hex(0x08090c), k / 2.), smoothstep(y + .002, y - .002, uv.y));
    }
    return col;
}
