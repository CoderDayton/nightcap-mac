// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// A city at night: three rows of towers whose windows go on and off.
#version 440
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

vec3 scene(vec2 uv, vec2 p, float a) {
    vec3 col = mix(hex(0x34245c), hex(0x07060f), smoothstep(.08, .8, uv.y));
    vec2 sky = p * 55.;
    float s = h(floor(sky));
    if (s > .985)
        col += vec3(.75, .74, .95) * (.35 + .35 * sin(T * (.6 + 2. * h(floor(sky) + 3.)) + s * 60.))
            * smoothstep(.14, .02, length(fract(sky) - .5)) * smoothstep(.45, .8, uv.y);

    // Far to near.
    for (int i = 0; i < 3; i++) {
        float fi = float(i);
        float dens = 15. - fi * 3.5;
        float x = p.x * dens + fi * 7.3;
        float id = floor(x), lx = fract(x);
        float top = .41 - fi * .11 + (h(vec2(id, fi)) - .4) * .24;
        vec3 wall = mix(hex(0x1d173a), hex(0x07060d), fi * .5);
        if (uv.y < top && lx > .04 && lx < .96) {
            col = wall;
            vec2 w = vec2(lx * 5., uv.y * (68. - fi * 15.));
            vec2 id2 = floor(w), f = fract(w);
            if (f.x > .28 && f.x < .72 && f.y > .28 && f.y < .72 && uv.y < top - .014) {
                float k = h(id2 + vec2(id * 13., fi * 31.));
                // Each window keeps its state for its own while, then may change.
                float turn = T / (9. + 24. * h(vec2(k, 2.))) + k * 7.;
                float now = step(.74, h(vec2(k * 91., floor(turn))));
                float before = step(.74, h(vec2(k * 91., floor(turn) - 1.)));
                float lit = mix(before, now, smoothstep(0., .04, fract(turn)));
                vec3 light = h(vec2(id, fi + 5.)) < .65 ? hex(0xffd193) : hex(0xab96ff);
                col = mix(wall * 1.5, light, lit * (.42 + .2 * fi));
            }
        }
        // A warning light on some roofs.
        vec2 mast = vec2((lx - .5) / dens, uv.y - top - .012);
        if (h(vec2(id, fi + 9.)) > .84)
            col += vec3(1., .25, .22) * smoothstep(.005, .001, length(mast)) * step(.5, fract(T * .45 + h(vec2(id, 4.))));
        col = mix(col, hex(0x4a3585), exp(-uv.y * 11.) * (.3 - .1 * fi));
    }
    return col;
}
