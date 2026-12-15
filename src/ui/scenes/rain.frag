// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Drops sliding down a fogged window, bending the streetlights behind it.
#version 440
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

vec3 night(vec2 p) {
    vec3 c = mix(hex(0x101318), hex(0x1b1f26), p.y);
    c += hex(0x7a6045) * smoothstep(.5, .8, fbm(p * 1.6 + 3.)) * .55;
    return c + hex(0x48596c) * smoothstep(.55, .85, fbm(p * 1.2 + 9.)) * .5;
}

vec3 scene(vec2 uv, vec2 p, float a) {
    vec2 ofs = vec2(0.);
    float wet = 0.;
    vec2 g = p * 26., id = floor(g), f = fract(g) - .5;
    float r = h(id);
    if (r > .7) {
        vec2 o = (vec2(h(id + 1.), h(id + 2.)) - .5) * .5;
        float life = fract(T * .03 + r * 7.);
        float rad = (.1 + .15 * h(id + 4.)) * smoothstep(0., .1, life) * smoothstep(1., .6, life);
        vec2 dv = f - o;
        if (length(dv) < rad) {
            ofs += dv / rad * .4;
            wet = max(wet, .6);
        }
    }
    for (int i = 0; i < 2; i++) {
        float k = float(i), cols = 6. + k * 5., cell = floor(p.x * cols);
        float rr = h(vec2(cell, 1. + k * 9.));
        float y = 1.2 - fract(T * (.03 + rr * .05) + rr) * 1.5;
        float x = (cell + .5 + (rr - .5) * .5) / cols + sin(y * 18. + rr * 6.) * .012;
        float rad = .02 - k * .007;
        vec2 dv = (p - vec2(x, y)) * vec2(1., .8);
        if (length(dv) < rad) {
            ofs += dv / rad;
            wet = 1.;
        }
        wet = max(wet, smoothstep(rad * .5, 0., abs(p.x - x)) * step(y, p.y) * smoothstep(y + .3, y, p.y) * .5);
    }
    vec3 col = night(p - ofs * .14);
    col = mix(col * .7 + hex(0x15181d) * .3, col, wet);
    return col + hex(0xc9cdd2) * smoothstep(.55, .95, dot(normalize(ofs + 1e-4), vec2(-.6, .8)))
        * min(length(ofs), 1.) * .1;
}
