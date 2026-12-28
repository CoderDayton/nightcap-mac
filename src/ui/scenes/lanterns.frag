// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Paper lanterns rising from dark water, which holds their light.
#version 440
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

const float kWater = .26;
const int kLanterns = 20;

// Where a lantern is, its height in xy units, and how near: 0 far, 1 near.
vec4 lantern(float i, float a) {
    float z = h(vec2(i, 3.));
    float rise = fract(h(vec2(i, 2.)) + T * mix(.007, .017, z));
    float x = h(vec2(i, 1.)) * a + sin(T * .23 + i * 2.1) * .018 + rise * .1 * (h(vec2(i, 4.)) - .5);
    return vec4(x, kWater + .02 + rise * (1.06 - kWater), mix(.008, .03, z * z), z);
}

float flicker(float i) { return .86 + .14 * n(vec2(i * 7., T * 3.)); }

vec3 scene(vec2 uv, vec2 p, float a) {
    if (uv.y < kWater) {
        float deep = kWater - uv.y;
        float ripple = sin(uv.y * 260. - T * 1.7 + 2.5 * sin(p.x * 23. + uv.y * 40.));
        vec3 col = mix(hex(0x1d142c), hex(0x04040a), deep / kWater);
        // Each lantern's light lies on the water as a broken streak under it.
        float light = 0.;
        for (int i = 0; i < kLanterns; i++) {
            vec4 l = lantern(float(i), a);
            float d = (p.x + ripple * (.001 + deep * .02) - l.x) / (l.z * .8);
            light += exp(-d * d) * l.w * flicker(float(i)) * smoothstep(1.1, .3, l.y);
        }
        return col + hex(0xff8a3c) * light * smoothstep(-.2, .9, ripple) * exp(-deep * 9.) * .5;
    }
    vec3 col = mix(hex(0x33203f), hex(0x070716), smoothstep(kWater, .85, uv.y));
    vec2 sky = p * 60.;
    float s = h(floor(sky));
    if (s > .988)
        col += vec3(.7, .7, .95) * (.3 + .3 * sin(T * (.5 + 2. * h(floor(sky) + 3.)) + s * 60.))
            * smoothstep(.14, .02, length(fract(sky) - .5)) * smoothstep(.5, .85, uv.y);
    // The far shore.
    float ridge = kWater + .055 + .022 * sin(p.x * 3.1 + 1.) + .012 * sin(p.x * 7.7 + 2.) + .004 * sin(p.x * 23.);
    if (uv.y < ridge) col = hex(0x0d0a17);
    for (int i = 0; i < kLanterns; i++) {
        float fi = float(i);
        vec4 l = lantern(fi, a);
        vec2 d = (p - l.xy) / l.z;
        // A domed top over sides that narrow to the foot.
        float wide = .62 + .2 * clamp(d.y + .45, 0., 1.);
        float side = abs(d.x) - wide;
        float dome = (length(vec2(d.x / wide, max(d.y - .35, 0.) / .65)) - 1.) * .65;
        float body = smoothstep(.12, -.08, max(max(side, dome), -d.y - 1.));
        vec3 paper = mix(hex(0xffd286), hex(0xe8582a), clamp(d.y * .55 + .5, 0., 1.));
        // The flame at its mouth.
        paper += vec3(.5, .42, .2) * exp(-dot(d + vec2(0., .85), d + vec2(0., .85)) * 4.);
        float bright = flicker(fi);
        col = mix(col, paper * bright * mix(.55, 1., l.w), body);
        col += hex(0xff8436) * exp(-dot(d, d) * .16) * .22 * l.w * bright;
    }
    return col;
}
