// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Green northern lights hanging over a pine shore, doubled in the still water below.
#version 440
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

const float kHorizon = .2;

// The sky at `at`, whose height counts up from the horizon.
vec3 sky(vec2 at) {
    vec3 col = mix(hex(0x0c1a17), hex(0x05090c), smoothstep(0., .7, at.y));
    for (int i = 0; i < 3; i++) {
        float k = float(i);
        float x = at.x * (1. + k * .35) + k * 4.3;
        // Each curtain's lower edge wanders; its light trails far up and stops short below.
        float edge = .2 + k * .15 + (fbm(vec2(x * 1.1 - T * (.012 + k * .004), k * 3.1)) - .5) * .42;
        float d = at.y - edge;
        float fall = d > 0. ? exp(-d * (6.5 - k)) : exp(d * 40.);
        float folds = .5 + .5 * n(vec2(x * 20. + fbm(vec2(x * 3., T * .04)) * 7., T * .1));
        float lit = smoothstep(.3, .7, fbm(vec2(x * .9 + T * .012, k + 9.)));
        vec3 tint = mix(hex(0x6fc488), hex(0x1c544c), smoothstep(0., .25, d));
        col += tint * fall * folds * lit * (.95 - k * .2);
    }
    vec2 g = at * 70., id = floor(g), f = fract(g) - .5;
    if (h(id) > .985) col += hex(0x8fa8a0) * smoothstep(.12, 0., length(f)) * (.25 + .15 * sin(T * .6 + h(id + 3.) * 40.));
    return col;
}

// How high the wooded shore stands above the horizon at x.
float shore(float x) {
    float hill = .012 + .07 * fbm(vec2(x * 2.2, 4.));
    float tree = x * 48., id = floor(tree), f = fract(tree) - .5;
    return hill + (.01 + .035 * h(vec2(id, 3.))) * max(0., 1. - abs(f) * 2.);
}

vec3 scene(vec2 uv, vec2 p, float a) {
    float up = uv.y - kHorizon;
    vec2 at = vec2(p.x, abs(up));
    // Below the horizon the same sky again, stirred a little, dimmed, and squashed so the curtains fit in the water.
    bool water = up < 0.;
    if (water) at.x += (n(vec2(p.x * 7., up * 110. + T * .6)) - .5) * .025 * smoothstep(0., .06, -up);
    vec3 col = sky(water ? vec2(at.x, at.y * 3.2) : at);
    col = mix(col, hex(0x030706), smoothstep(.003, -.003, at.y - shore(at.x)));
    return water ? col * (.7 + .3 * up / kHorizon) : col;
}
