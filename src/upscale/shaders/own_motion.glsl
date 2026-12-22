// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Motion drawn for characters, which the camera's cannot explain. A pixel that
// has it needs neither of held_motion.glsl's guesses.
//
// Included after held_motion.glsl. The includer declares `sampler2D
// OwnMotion`: xy is how far, in UV, the surface was from here last frame, z
// its reverse-Z then, and z is 0 where none was drawn.

bool HasOwnMotion(vec3 own) { return own.z > 0.0; }

// DepthMismatch for a pixel with its own motion. `drift` is last frame's
// jitter less this one's, in render pixels.
float OwnMismatch(vec3 own, ivec2 pixel, uvec2 renderSize, vec2 drift)
{
    return DepthMismatch((vec2(pixel) + 0.5 + drift) / vec2(renderSize) + own.xy, own.z);
}
