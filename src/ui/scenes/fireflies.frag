// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// A dark field whose fireflies flash together in a wave, then go dark.
#version 440
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

float grass(vec2 p, float dens, float hgt, float seed) {
    float bx = p.x * dens, id = floor(bx), lx = fract(bx) - .5;
    float lean = (h(vec2(id, seed + 1.)) - .5) * .9 + sin(T * .4 + id * .7) * .08;
    float top = hgt * (.4 + 1.2 * h(vec2(id, seed))) * (.6 + .8 * n(vec2(id * .3, seed)));
    float t = p.y / top;
    return step(abs(lx - lean * t * t), .42 * (1. - t)) * step(p.y, top);
}

vec3 scene(vec2 uv, vec2 p, float a) {
    vec3 col = mix(hex(0x0f1512), hex(0x060807), uv.y);
    col += hex(0x1a221d) * smoothstep(.45, .7, fbm(p * vec2(1.5, 4.) + vec2(T * .004, 0.)))
        * smoothstep(.5, .1, uv.y) * .6;
    for (int i = 0; i < 30; i++) {
        float fi = float(i);
        vec2 b = vec2(h(vec2(fi, 1.)) * a, .1 + h(vec2(fi, 2.)) * .5);
        b += (vec2(n(vec2(fi, T * .07)), n(vec2(fi + 40., T * .06))) - .5) * .14;
        float ph = fract((T - b.x * 1.6) / 8. + h(vec2(fi, 5.)) * .02) / .4;
        float flash = ph < 1. ? pow(max(0., sin(ph * 3.1416 * 6.)), 6.) : 0.;
        float d = length(p - b);
        col += hex(0xc6d27e) * flash * (smoothstep(.006, .0, d) * .8 + exp(-d * d * 180.) * .12);
    }
    col = mix(col, hex(0x0c110e), grass(p, 34., .16, 3.) * .85);
    return mix(col, hex(0x030504), grass(p + vec2(.37, 0.), 22., .11, 7.));
}
