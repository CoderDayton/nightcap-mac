// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Cherry petals falling at dusk, tumbling as they go.
#version 440
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

vec3 scene(vec2 uv, vec2 p, float a) {
    vec3 col = mix(hex(0x3a2d33), hex(0x1a1720), smoothstep(0., .8, uv.y));
    col += hex(0x2b2026) * fbm(p * 2. + vec2(T * .005, 0.)) * .5;
    for (int i = 0; i < 3; i++) {
        float k = float(i), s = 11. - k * 3.5;
        vec2 g = p * s + vec2(-T * (.10 + k * .07), T * (.16 + k * .1)) * s * .35;
        vec2 id = floor(g), f = fract(g) - .5;
        float r = h(id + k * 17.);
        if (r < .06 + k * .03) {
            float ph = r * 97.;
            vec2 l = f - (vec2(h(id + 5.), h(id + 9.)) - .5) * .4;
            float ang = ph + T * (.25 + r);
            l = mat2(cos(ang), -sin(ang), sin(ang), cos(ang)) * l;
            float tumble = cos(T * (.7 + fract(ph) * .9) + ph);
            l.x /= max(abs(tumble), .12);
            float d = length(l * vec2(1., 1.7)) + .04 * smoothstep(.0, .1, l.y) * (1. - abs(l.x) * 8.);
            float soft = .015 + k * .025;
            float m = smoothstep(.13 + soft, .13 - soft, d);
            col = mix(col, hex(0xe2b4bc) * (.55 + .45 * pow(abs(tumble), 3.)), m * (.6 + k * .18));
        }
    }
    return col;
}
