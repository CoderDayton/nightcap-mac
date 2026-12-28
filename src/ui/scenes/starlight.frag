// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Nightcap's mark in twinkling characters, among a few loose stars on black. Drawn at full resolution, as the
// characters are single pixels wide.
#version 440
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

const vec2 kCell = vec2(12., 14.);

float side(vec2 p, vec2 a, vec2 b) { return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x); }
bool inside(vec2 p, vec2 a, vec2 b, vec2 c) {
    float u = side(p, a, b), v = side(p, b, c), w = side(p, c, a);
    return (u >= 0. && v >= 0. && w >= 0.) || (u <= 0. && v <= 0. && w <= 0.);
}

// The mark at a point of its SVG: 0 outside, 1 the holed square, 2 the left fold, 3 the right fold.
float facet(vec2 q) {
    if (inside(q, vec2(81.4, 48.7), vec2(71.2, 86.7), vec2(27.7, 75.1))) return 3.;
    if (inside(q, vec2(23.4, 33.2), vec2(56.7, 82.9), vec2(13.3, 71.2))) return 2.;
    // The square and its hole, turned 15 degrees.
    vec2 d = q - 50.;
    vec2 r = vec2(d.x * .9659 + d.y * .2588, d.y * .9659 - d.x * .2588);
    float m = max(abs(r.x), abs(r.y));
    return m <= 30. && m >= 9. ? 1. : 0.;
}

// How near a point is to the stroke from a to b.
float off(vec2 q, vec2 a, vec2 b) {
    vec2 along = b - a, to = q - a;
    return length(to - along * clamp(dot(to, along) / dot(along, along), 0., 1.));
}

// A 5x5 character as its top three rows and bottom two, five bits a row. In order: . : + * # @
vec2 glyph(float g) {
    if (g < .5) return vec2(4096., 0.);
    if (g < 1.5) return vec2(128., 4.);
    if (g < 2.5) return vec2(31876., 132.);
    if (g < 3.5) return vec2(32213., 686.);
    if (g < 4.5) return vec2(11242., 351.);
    return vec2(28654., 479.);
}

// Whether the character has ink at a pixel of its cell, each bit two pixels square.
float ink(float g, vec2 px) {
    vec2 b = floor((px - vec2(1., 2.)) / 2.);
    if (b.x < 0. || b.x > 4. || b.y < 0. || b.y > 4.) return 0.;
    vec2 rows = glyph(g);
    float bits = b.y < 3. ? rows.x : rows.y;
    float at = (b.y < 3. ? b.y : b.y - 3.) * 5. + b.x;
    return mod(floor(bits / floor(exp2(at) + .5)), 2.);
}

vec3 scene(vec2 uv, vec2 p, float a) {
    vec2 pos = vec2(uv.x, 1. - uv.y) * area;
    vec2 cell = floor(pos / kCell);
    vec2 px = pos - cell * kCell;
    float seed = h(cell), other = h(cell + 17.3);

    // Right of centre, where the page area is, past the sidebar.
    float size = min(area.x, area.y) * .74;
    vec2 q = ((cell + .5) * kCell - area * vec2(.6, .46)) / size * 79. + 50.;
    float f = facet(q);

    float wave = .5 + .5 * sin(T * (.7 + 2. * other) + 6.283 * seed);
    float flare = pow(max(0., sin(T * (.35 + .4 * other) + 40. * seed)), 48.);
    vec3 white = vec3(.92, .9, 1.);
    vec3 col = vec3(0.);
    float g = 0.;
    if (f > 0.) {
        g = f < 1.5 ? (seed < .5 ? 1. : 2.) : f < 2.5 ? (seed < .6 ? 3. : 2.) : (seed < .5 ? 4. : 5.);
        vec3 shade = f < 1.5 ? hex(0x5640c8) : f < 2.5 ? hex(0x8266ee) : hex(0xb4a0ff);
        // A slow band of light crossing the mark.
        float sweep = exp(-pow((q.x + q.y) * .5 - (fract(T / 9.) * 180. - 40.), 2.) / 40.);
        // The mark's two lit creases, which part the folds from the square.
        float crease = min(off(q, vec2(23.5, 33.), vec2(52.3, 76.2)), off(q, vec2(81.4, 48.6), vec2(27.7, 75.)));
        if (crease < 1.3) {
            shade = hex(0xe4dcff);
            g = 4.;
        }
        col = shade * (.6 + .4 * wave + .7 * sweep) + white * flare;
        if (flare > .4) g = 3.;
    } else if (seed > .968) {
        g = other < .65 ? 0. : other < .9 ? 2. : 3.;
        col = hex(0xc4bbf0) * (.12 + .55 * wave * wave) + white * flare * .8;
    }
    vec3 out_color = col * ink(g, px);
    // A bright one glows a little past its strokes.
    out_color += col * flare * exp(-dot(px - kCell * .5, px - kCell * .5) / 18.) * .3;
    return out_color;
}
