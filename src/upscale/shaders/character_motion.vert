// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// A character's vertex where the client's own shaders put it, this frame and
// last. The bones are 3x4 matrices, row by row, and the sums keep the client's
// order, so its depth comes out the same to within rounding.

#version 460

layout(location = 0) in vec4 Position;
#ifdef WEIGHTED
layout(location = 1) in uvec4 Bones;
layout(location = 2) in uvec4 Weights;
#else
layout(location = 1) in uvec4 Part;
#endif

// Each frame's part: the two view-projections, then poses and tables.
layout(std430, set = 0, binding = 0) readonly buffer Rows { vec4 rows[]; };

// Where in `rows` this draw's bones are, now and last frame, and the table
// that gives a part's bone: 0 when the part is the bone. Then its cameras.
layout(push_constant) uniform Draw
{
    uint now;
    uint before;
    uint table;
    uint cameras;
};

layout(location = 0) out vec4 ClipNow;
layout(location = 1) out vec4 ClipBefore;

invariant gl_Position;

vec4 Clip(uint camera, uint pose)
{
    vec4 bone[3];
#ifdef WEIGHTED
    vec4 share = vec4(Weights) * 0.00392156886;
    for (uint r = 0; r < 3; ++r)
    {
        bone[r] = rows[pose + Bones.x * 3 + r] * share.x + rows[pose + Bones.y * 3 + r] * share.y +
                  rows[pose + Bones.z * 3 + r] * share.z + rows[pose + Bones.w * 3 + r] * share.w;
    }
#else
    uint index = table == 0 ? Part.x : uint(rows[table + Part.x / 4][Part.x % 4]);
    for (uint r = 0; r < 3; ++r) bone[r] = rows[pose + index * 3 + r];
#endif
    vec4 world = vec4(dot(bone[0], Position), dot(bone[1], Position), dot(bone[2], Position), 1.0);
    return vec4(dot(world, rows[camera]), dot(world, rows[camera + 1]), dot(world, rows[camera + 2]),
                dot(world, rows[camera + 3]));
}

void main()
{
    ClipNow = Clip(cameras, now);
    ClipBefore = Clip(cameras + 4, before);
    gl_Position = ClipNow;
}
