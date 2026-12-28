// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// What every animated background shares. Each scene's .frag includes this and defines `scene`. Scene.qml draws most
// at half the window's resolution; `area` and `radius` are in the item's own pixels, `time` in seconds.

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec2 area;
    float time;
    float radius;
};

float T;

// uv runs from the bottom left, 0 to 1; p is uv with x stretched by the aspect ratio a.
vec3 scene(vec2 uv, vec2 p, float a);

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
// 0xRRGGBB to a color. Float math, as Qt's GLSL 1.20 and ES 2 builds of these shaders have no bit operators.
vec3 hex(int c) {
    float f = float(c);
    return vec3(floor(f / 65536.), mod(floor(f / 256.), 256.), mod(f, 256.)) / 255.;
}

void main() {
    T = time;
    vec2 pos = qt_TexCoord0 * area;
    vec2 uv = vec2(qt_TexCoord0.x, 1. - qt_TexCoord0.y);
    float a = area.x / area.y;
    vec3 col = scene(uv, vec2(uv.x * a, uv.y), a);
    col += (h(pos + fract(T * 7.13) * 91.) - .5) * .02;
    // The window's rounded corners.
    vec2 q = abs(pos - area * .5) - (area * .5 - radius);
    float edge = length(max(q, 0.)) + min(max(q.x, q.y), 0.) - radius;
    fragColor = vec4(col, 1.) * clamp(.5 - edge, 0., 1.) * qt_Opacity;
}
