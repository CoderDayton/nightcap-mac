// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// How surely nothing moved on its own in an 8x8 group: whether the camera's
// motion, or none on screen, explains the group's nearest surface. 64 pixels
// tell where one pixel's patch cannot, as detail finer than a pixel comes and
// goes with the jitter.
//
// Included after held_motion.glsl. The includer defines `float
// CurrentLuma(ivec2 at)`, this frame's ToneLuma, `float CurrentZ(ivec2 at)`,
// 1 - conventional depth, and `vec2 CameraShift(ivec2 at, float z)`, how far
// back in render pixels the camera's motion puts a pixel.

// Mean luma outside last frame's range at which the group did move.
const float kGroupMoved = 0.01;
const int kGroup = 64;

shared float groupZ[kGroup];
// How far each pixel lies outside with the camera's motion and with none, and
// 1 if it is on the nearest surface.
shared vec3 groupOutside[kGroup];
shared vec3 groupNearest;
shared float groupStill;

float Outside(vec2 at, float luma)
{
    vec2 range = PreviousRange(at);
    return max(max(range.x - luma, luma - range.y), 0.0);
}

// 0 to 1. Every invocation of the group calls this, those past the image included.
float GroupStill(uvec2 size, vec2 drift)
{
    int self = int(gl_LocalInvocationIndex);
    ivec2 corner = ivec2(gl_WorkGroupID.xy) * 8;
    ivec2 last = ivec2(size) - 1;
    ivec2 at = min(corner + ivec2(gl_LocalInvocationID.xy), last);
    float z = CurrentZ(at);
    groupZ[self] = z;
    barrier();
    if (self == 0)
    {
        int nearest = 0;
        for (int i = 1; i < kGroup; ++i)
        {
            if (groupZ[i] > groupZ[nearest]) nearest = i;
        }
        float surface = groupZ[nearest];
        groupNearest = vec3(CameraShift(min(corner + ivec2(nearest % 8, nearest / 8), last), surface), surface);
    }
    barrier();
    vec3 mine = vec3(0.0);
    if (abs(z - groupNearest.z) <= 2.0 * kSlack * groupNearest.z)
    {
        float luma = CurrentLuma(at);
        vec2 before = vec2(at) + 0.5 + drift;
        mine = vec3(Outside(before + groupNearest.xy, luma), Outside(before, luma), 1.0);
    }
    groupOutside[self] = mine;
    barrier();
    if (self == 0)
    {
        vec3 sum = vec3(0.0);
        for (int i = 0; i < kGroup; ++i) sum += groupOutside[i];
        groupStill = 1.0 - clamp(min(sum.x, sum.y) / (max(sum.z, 1.0) * kGroupMoved), 0.0, 1.0);
    }
    barrier();
    return groupStill;
}
