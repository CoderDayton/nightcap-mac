// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <variant>

#include "nightcap/base/result.h"

struct SDL_Gamepad;

namespace nightcap::platform {

enum class GamepadFamily { kUnknown, kXbox, kPlayStation4, kPlayStation5, kNintendoSwitch };

struct GamepadDescriptor {
    GamepadFamily family = GamepadFamily::kUnknown;
    std::string name;
    std::uint32_t buttons = 0;
    std::uint32_t axes = 0;
    bool rumble = false;
    bool trigger_rumble = false;
};

struct GamepadRumble {
    std::uint16_t low = 0;
    std::uint16_t high = 0;
    std::uint16_t left_trigger = 0;
    std::uint16_t right_trigger = 0;

    bool operator==(const GamepadRumble&) const = default;
};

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

struct StickAt {
    double x = 0.0;
    double y = 0.0;
};

// Radial, with the rest of the travel stretched back to the full range.
inline StickAt PastDeadzone(StickAt at, double deadzone) {
    if (deadzone <= 0) return at;
    const double length = std::hypot(at.x, at.y);
    if (length <= deadzone) return {};
    // A square-gated stick reaches past radius 1 in the corners; capping the
    // radius would cut a full diagonal to 71% on each axis.
    const double scale = (length - deadzone) / ((1.0 - deadzone) * length);
    return {std::clamp(at.x * scale, -1.0, 1.0), std::clamp(at.y * scale, -1.0, 1.0)};
}

bool RumbleGamepad(std::int64_t instance_id, const GamepadRumble& motors, std::string* error);

class SdlGamepadManager final {
public:
    using EventFn = void (*)(void*, const GamepadEvent&);

    SdlGamepadManager() = default;
    SdlGamepadManager(const SdlGamepadManager&) = delete;
    SdlGamepadManager& operator=(const SdlGamepadManager&) = delete;
    ~SdlGamepadManager();

    Result<void> initialize(void* context, EventFn emit);
    bool handle_event(const GamepadEvent& event);
    void shutdown();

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
