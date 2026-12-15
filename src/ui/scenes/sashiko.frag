// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Rows of cross stitches on a slowly shifting cloth. Ripples pass out from the middle, drawing each stitch long as they
// reach it, while the thread turns from umbra to indigo and back around the center.
#version 440
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Lengths are for a window 400 px on its short side, and grow with it.
const float kGap = 22.;
const float kArm = 4.6;
const float kThread = 1.5;
// How much longer a stitch gets on a ripple's crest.
const float kPull = .8;
const float kWavelength = 260.;
const float kRippleSpeed = 1.4;
const float kTau = 6.2831853;
const int kGround = 0x0d0a0c;
const int kUmbra = 0x72585e;
const int kIndigo = 0x7378d8;

// Umbra to indigo and back over a full turn, so no seam shows.
vec3 thread(float turn) { return mix(hex(kUmbra), hex(kIndigo), .5 - .5 * cos(kTau * turn)); }

// Distance to an X whose two bars are `arm` long and `half_width` wide on each side of the middle.
float cross_stitch(vec2 at, float arm, float half_width) {
    vec2 along = abs(vec2(at.x + at.y, at.y - at.x)) * .7071068;
    return max(max(along.x, along.y) - arm, min(along.x, along.y) - half_width);
}

// A soft round light, fading to nothing at `reach`.
float lamp(vec2 px, vec2 center, float reach) { return 1. - smoothstep(0., reach, distance(px, center)); }

vec3 scene(vec2 uv, vec2 p, float a) {
    vec2 px = uv * area;
    float longest = max(area.x, area.y);
    vec3 col = hex(kGround);
    vec2 first = area * vec2(.30 + .18 * sin(T * .55), .40 + .14 * cos(T * .6));
    vec2 second = area * vec2(.72 + .14 * cos(T * .7), .58 + .14 * sin(T * .5));
    col += hex(kIndigo) * .12 * lamp(px, first, longest * .55);
    col += hex(kUmbra) * .18 * lamp(px, second, longest * .45);

    // The cloth: pixels from the middle, pushed about by two slow sine waves.
    vec2 cloth = px - area * .5;
    cloth += sin(cloth.yx * .012 + T * vec2(.3, -.25)) * 12.;

    float unit = min(area.x, area.y) / 400.;
    float gap = kGap * unit;
    vec2 stitch = (floor(cloth / gap) + .5) * gap;
    float out_from_middle = length(stitch);
    float crest = max(0., sin(out_from_middle / kWavelength * kTau - T * kRippleSpeed));
    float d = cross_stitch(cloth - stitch, kArm * (1. + kPull * crest) * unit, kThread * unit);
    float cover = 1. - smoothstep(-1.1, 1.1, d);

    float turn = fract(atan(stitch.y, stitch.x) / kTau + .5 + T * .012);
    float strength = clamp(.58 - out_from_middle / length(area * .5) * .08 + crest * .45, 0., 1.);
    return col + thread(turn) * cover * strength * (1. + .7 * crest) * .75;
}
