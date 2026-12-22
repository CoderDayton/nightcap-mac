// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Writes own_motion.glsl's image where the character is what the scene shows.
// Both directions of the depth test matter: behind is hidden, and in front is a
// hole the client's texture cut out.

#version 460

layout(location = 0) in vec4 ClipNow;
layout(location = 1) in vec4 ClipBefore;

#ifdef MULTISAMPLED
layout(set = 0, binding = 1) uniform sampler2DMS Depth;
#else
layout(set = 0, binding = 1) uniform sampler2D Depth;
#endif

layout(location = 0) out vec4 Motion;

void main()
{
    // gl_FragCoord.z has the depth bias in it.
    float z = ClipNow.z / ClipNow.w;
    // A sample or a rounding away: the surface's own slope across a pixel.
    float slack = fwidth(z) + z * 0.001;
    if (abs(texelFetch(Depth, ivec2(gl_FragCoord.xy), 0).r - z) > slack || ClipBefore.w <= 0.0) discard;
    vec2 moved = ClipBefore.xy / ClipBefore.w - ClipNow.xy / ClipNow.w;
    Motion = vec4(moved * vec2(0.5, -0.5), ClipBefore.z / ClipBefore.w, 0.0);
}
