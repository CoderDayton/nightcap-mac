// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Deep water under a bright, rippling surface, light fanning down through it.
#version 440
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

vec3 scene(vec2 uv, vec2 p, float a) {
    vec2 sun = vec2(.46 * a, 1.6);
    vec3 col = mix(hex(0x03091a), hex(0x0d3150), pow(uv.y, 1.2));
    col += hex(0x0f3a58) * exp(-length((p - vec2(sun.x, 1.)) * vec2(1., 1.8)) * 2.4) * .9;
    vec2 q = vec2(p.x * 3.5, uv.y * 16.) + vec2(T * .04, T * .02);
    float w = fbm(q + fbm(q * .8 - T * .03) * 1.2);
    col += hex(0x86bcd2) * pow(w, 2.2) * smoothstep(.86, 1., uv.y) * exp(-abs(p.x - sun.x) * 1.4) * .9;
    vec2 ds = p - sun;
    float ang = atan(ds.x, -ds.y);
    float rays = pow(n(vec2(ang * 16., T * .05)), 2.5) * .8 + pow(n(vec2(ang * 41. + 3., -T * .04)), 4.) * .5;
    rays *= .6 + .4 * n(vec2(ang * 9. - 2., T * .02));
    col += hex(0x5f9fbe) * rays * pow(uv.y, 1.3) * exp(-abs(ang) * 2.2) * .85;
    vec2 g = p * 34. + vec2(0., T * .2);
    g.x += sin(g.y * .2) * .3;
    vec2 id = floor(g), f = fract(g) - .5;
    if (h(id) > .975) col += hex(0x9cc0d4) * smoothstep(.1, 0., length(f)) * .16 * (.3 + uv.y);
    return col * (1. - .3 * smoothstep(.4, 1.1, length((uv - vec2(.5, .65)) * vec2(1.2, 1.))));
}
