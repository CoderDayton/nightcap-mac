// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// The launcher's animated backgrounds, one per value of `scene` (launcher.background_scene in order). Drawn at half
// the window's resolution; `area` and `radius` are in the item's own pixels, `time` in seconds.
#version 440

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec2 area;
    float time;
    float radius;
    int scene;
};

float T;

float h(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
float n(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3. - 2. * f);
    return mix(mix(h(i), h(i + vec2(1, 0)), f.x), mix(h(i + vec2(0, 1)), h(i + 1.), f.x), f.y);
}
float fbm(vec2 p) {
    float s = 0., a = .5;
    for (int i = 0; i < 5; i++) {
        s += a * n(p);
        p = p * 2.03 + vec2(1.7, 9.2);
        a *= .5;
    }
    return s;
}
// 0xRRGGBB to a color. Float math, as Qt's GLSL 1.20 and ES 2 builds of this shader have no bit operators.
vec3 hex(int c) {
    float f = float(c);
    return vec3(floor(f / 65536.), mod(floor(f / 256.), 256.), mod(f, 256.)) / 255.;
}

// A low moon behind misty ridges, thin cloud drawn across it.
vec3 moonrise(vec2 uv, vec2 p, float a) {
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

// Deep water under a bright, rippling surface, light fanning down through it.
vec3 abyss(vec2 uv, vec2 p, float a) {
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

// Cherry petals falling at dusk, tumbling as they go.
vec3 hanami(vec2 uv, vec2 p, float a) {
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

float rings(vec2 q, vec2 c, float count) {
    float v = length(q - c) * 6., band = fract(v);
    return smoothstep(.0, .04, band) * smoothstep(.2, .13, band) * step(v, count);
}

// Ink rings floating on water, pulled out of shape by the current.
vec3 suminagashi(vec2 uv, vec2 p, float a) {
    vec2 q = p;
    q += (vec2(fbm(q * 1.4 + T * .012), fbm(q * 1.4 + vec2(5.2, 1.3) - T * .01)) - .5) * .75;
    q += vec2(sin(q.y * 3. + T * .03), cos(q.x * 2.4 - T * .025)) * .05;
    vec2 c1 = vec2(.32 * a, .58), c2 = vec2(.78 * a, .3);
    float i1 = rings(q, c1, 7.), i2 = rings(q, c2, 5.);
    float ink = max(i1, i2 * (1. - step(length(q - c1) * 6., 7.)));
    vec3 col = mix(hex(0x1d2024), hex(0x25292e), uv.y);
    col = mix(col, hex(0x0c0d0f), ink * .7);
    return mix(col, hex(0x2c3858), step(abs(floor(length(q - c2) * 6.) - 3.), .5) * i2);
}

vec3 night(vec2 p) {
    vec3 c = mix(hex(0x101318), hex(0x1b1f26), p.y);
    c += hex(0x7a6045) * smoothstep(.5, .8, fbm(p * 1.6 + 3.)) * .55;
    return c + hex(0x48596c) * smoothstep(.55, .85, fbm(p * 1.2 + 9.)) * .5;
}

// Drops sliding down a fogged window, bending the streetlights behind it.
vec3 rain(vec2 uv, vec2 p, float a) {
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

float grass(vec2 p, float dens, float hgt, float seed) {
    float bx = p.x * dens, id = floor(bx), lx = fract(bx) - .5;
    float lean = (h(vec2(id, seed + 1.)) - .5) * .9 + sin(T * .4 + id * .7) * .08;
    float top = hgt * (.4 + 1.2 * h(vec2(id, seed))) * (.6 + .8 * n(vec2(id * .3, seed)));
    float t = p.y / top;
    return step(abs(lx - lean * t * t), .42 * (1. - t)) * step(p.y, top);
}

// A dark field whose fireflies flash together in a wave, then go dark.
vec3 fireflies(vec2 uv, vec2 p, float a) {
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

void main() {
    T = time;
    vec2 pos = qt_TexCoord0 * area;
    vec2 uv = vec2(qt_TexCoord0.x, 1. - qt_TexCoord0.y);
    float a = area.x / area.y;
    vec2 p = vec2(uv.x * a, uv.y);
    vec3 col;
    if (scene == 1)
        col = abyss(uv, p, a);
    else if (scene == 2)
        col = hanami(uv, p, a);
    else if (scene == 3)
        col = suminagashi(uv, p, a);
    else if (scene == 4)
        col = rain(uv, p, a);
    else if (scene == 5)
        col = fireflies(uv, p, a);
    else
        col = moonrise(uv, p, a);
    col += (h(pos + fract(T * 7.13) * 91.) - .5) * .02;
    // The window's rounded corners.
    vec2 q = abs(pos - area * .5) - (area * .5 - radius);
    float edge = length(max(q, 0.)) + min(max(q.x, q.y), 0.) - radius;
    fragColor = vec4(col, 1.) * clamp(.5 - edge, 0., 1.) * qt_Opacity;
}
