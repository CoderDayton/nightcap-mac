// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// FSR 2's auto-reactive value, for FSR 3.1 and TAA: 0.9 where see-through
// draws changed the tone-mapped scene by 0.2 or more in any channel.

vec3 LinearColor(vec3 c) { return 4.0 * c * c; }

vec3 Tonemap(vec3 c) { return c / (max(max(c.r, c.g), c.b) + 1.0); }

float SeeThroughMask(vec3 scene, vec3 opaque) {
  const vec3 change = abs(Tonemap(LinearColor(scene)) - Tonemap(LinearColor(opaque)));
  return max(change.r, max(change.g, change.b)) < 0.2 ? 0.0 : 0.9;
}
