// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

// Gamepad events and the SDL owner that produces them.

#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <variant>

#include "nightcap/base/result.h"

struct SDL_Gamepad;

namespace nightcap::platform {

enum class GamepadFamily { kUnknown, kXbox, kPlayStation4, kPlayStation5 };

struct GamepadDescriptor {
  GamepadFamily family = GamepadFamily::kUnknown;
  std::string name;
  // Bit positions are SDL's standardized gamepad buttons and axes, not raw
  // joystick indices.
  std::uint32_t buttons = 0;
  std::uint32_t axes = 0;
  bool rumble = false;
  bool trigger_rumble = false;
};

struct GamepadRumble {
  std::uint16_t low = 0, high = 0, left_trigger = 0, right_trigger = 0;
  bool operator==(const GamepadRumble&) const = default;
};

bool RumbleGamepad(std::int64_t instance_id, const GamepadRumble& motors, std::string* error);

struct GamepadConnectionEvent {
  std::int64_t instance_id = 0;
  bool connected = false;
  GamepadDescriptor descriptor{};
  bool remapped = false;
};

struct GamepadAxisEvent {
  std::int64_t instance_id = 0;
  std::uint8_t axis = 0;
  std::int16_t value = 0;
};

struct GamepadButtonEvent {
  std::int64_t instance_id = 0;
  std::uint8_t button = 0;
  bool pressed = false;
};

using GamepadPayload = std::variant<GamepadConnectionEvent, GamepadAxisEvent, GamepadButtonEvent>;

struct GamepadEvent {
  std::uint64_t timestamp_ns = 0;
  GamepadPayload payload;
};

// Main-thread owner: it consumes gamepad events from the existing SDL pump
// and never creates another event loop.
class SdlGamepadManager final {
 public:
  using EventFn = void (*)(void*, const GamepadEvent&);

  ~SdlGamepadManager();
  SdlGamepadManager() = default;
  SdlGamepadManager(const SdlGamepadManager&) = delete;
  SdlGamepadManager& operator=(const SdlGamepadManager&) = delete;

  // Opens the gamepads already attached and reports each as connected.
  Result<void> initialize(void* context, EventFn emit);
  void shutdown();
  // False when the event is not one this owner handles.
  bool handle_event(const GamepadEvent& event);

 private:
  SDL_Gamepad* open(std::uint32_t id);
  void remove(std::uint32_t id);
  void describe(std::uint32_t id, SDL_Gamepad* gamepad, bool remapped);
  void emit_state(std::uint32_t id, SDL_Gamepad* gamepad);
  void emit(GamepadPayload payload);

  std::map<std::uint32_t, SDL_Gamepad*> gamepads_;
  void* context_ = nullptr;
  EventFn emit_ = nullptr;
  bool initialized_ = false;
};

}
