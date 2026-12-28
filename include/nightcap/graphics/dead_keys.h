// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_GRAPHICS_DEAD_KEYS_H_
#define NIGHTCAP_GRAPHICS_DEAD_KEYS_H_

#include <array>
#include <cstdint>
#include <map>
#include <string_view>

struct SDL_Window;

namespace nightcap::graphics {

// By Linux key code: the dead key's xkb symbol alone, with Shift, with AltGr and with both; 0 where it isn't dead.
// Compose counts as one.
using DeadKeys = std::map<std::uint32_t, std::array<std::uint32_t, 4>>;

// SDL reports a dead key as a plain accent, so this reads the compositor's own keymap. Empty off Wayland. Main thread
// only.
DeadKeys FindDeadKeys(SDL_Window* window);
DeadKeys DeadKeysIn(std::string_view keymap, std::uint32_t group);

}  // namespace nightcap::graphics

#endif
