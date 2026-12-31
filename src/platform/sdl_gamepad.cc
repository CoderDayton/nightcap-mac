// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <SDL3/SDL.h>

#include <cstdio>
#include <limits>
#include <type_traits>

#include "nightcap/platform/input/gamepad.h"

namespace nightcap::platform {
namespace {

static_assert(SDL_GAMEPAD_BUTTON_COUNT <= 32 && SDL_GAMEPAD_AXIS_COUNT <= 32);

constexpr std::uint32_t kRumbleHoldMs = 0xFFFF;

std::string SdlMessage() {
    const char* error = SDL_GetError();
    return error != nullptr && error[0] != '\0' ? error : "unknown SDL error";
}

GamepadFamily FamilyOf(SDL_GamepadType type) {
    switch (type) {
    case SDL_GAMEPAD_TYPE_XBOX360:
    case SDL_GAMEPAD_TYPE_XBOXONE: return GamepadFamily::kXbox;
    case SDL_GAMEPAD_TYPE_PS3:
    case SDL_GAMEPAD_TYPE_PS4: return GamepadFamily::kPlayStation4;
    case SDL_GAMEPAD_TYPE_PS5: return GamepadFamily::kPlayStation5;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: return GamepadFamily::kNintendoSwitch;
    default: return GamepadFamily::kUnknown;
    }
}

bool HasCapability(SDL_Gamepad* gamepad, const char* property) {
    return SDL_GetBooleanProperty(SDL_GetGamepadProperties(gamepad), property, false);
}

bool ValidId(std::int64_t id) { return id > 0 && id <= std::numeric_limits<std::uint32_t>::max(); }

}

SdlGamepadManager::~SdlGamepadManager() { shutdown(); }

Result<void> SdlGamepadManager::initialize(void* context, EventFn sink) {
    if (initialized_ || sink == nullptr) return fail("gamepad owner is already initialized or has no sink");
    // udev's announcements don't reach other network namespaces; watching /dev/input works in all.
    SDL_SetHint("SDL_JOYSTICK_DISABLE_UDEV", "1");
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) return fail("SDL gamepad initialization failed: " + SdlMessage());
    context_ = context;
    emit_ = sink;
    initialized_ = true;
    SDL_SetGamepadEventsEnabled(true);
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    if (ids == nullptr) {
        const std::string message = "SDL gamepad enumeration failed: " + SdlMessage();
        shutdown();
        return fail(message);
    }
    for (int i = 0; i < count; ++i) open(ids[i]);
    SDL_free(ids);
    return {};
}

void SdlGamepadManager::shutdown() {
    if (!initialized_) return;
    while (!gamepads_.empty()) remove(gamepads_.begin()->first);
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    initialized_ = false;
    context_ = nullptr;
    emit_ = nullptr;
}

bool SdlGamepadManager::handle_event(const GamepadEvent& event) {
    if (!initialized_) return false;
    return std::visit(
        [&](const auto& payload) {
            using Payload = std::decay_t<decltype(payload)>;
            if (!ValidId(payload.instance_id)) return true;
            const auto id = static_cast<std::uint32_t>(payload.instance_id);
            if constexpr (std::is_same_v<Payload, GamepadConnectionEvent>) {
                const auto found = gamepads_.find(id);
                if (!payload.connected) {
                    if (found != gamepads_.end()) remove(id);
                } else if (payload.remapped && found != gamepads_.end()) {
                    describe(id, found->second, true);
                    emit_state(id, found->second);
                } else {
                    open(id);
                }
            } else {
                if (!gamepads_.contains(id) && open(id) == nullptr) return true;
                emit_(context_, event);
            }
            return true;
        },
        event.payload);
}

SDL_Gamepad* SdlGamepadManager::open(std::uint32_t id) {
    if (const auto found = gamepads_.find(id); found != gamepads_.end()) return found->second;
    SDL_Gamepad* gamepad = SDL_OpenGamepad(id);
    if (gamepad == nullptr) {
        std::fprintf(stderr, "[nightcap] gamepad: cannot open SDL device %u: %s\n", id, SdlMessage().c_str());
        return nullptr;
    }
    gamepads_[id] = gamepad;
    describe(id, gamepad, false);
    emit_state(id, gamepad);
    return gamepad;
}

void SdlGamepadManager::remove(std::uint32_t id) {
    const auto found = gamepads_.find(id);
    if (found == gamepads_.end()) return;
    SDL_Gamepad* gamepad = found->second;
    gamepads_.erase(found);
    GamepadConnectionEvent gone;
    gone.instance_id = id;
    emit(gone);
    SDL_CloseGamepad(gamepad);
}

void SdlGamepadManager::describe(std::uint32_t id, SDL_Gamepad* gamepad, bool remapped) {
    GamepadConnectionEvent connection;
    connection.instance_id = id;
    connection.connected = true;
    connection.remapped = remapped;
    GamepadDescriptor& d = connection.descriptor;
    d.family = FamilyOf(SDL_GetGamepadType(gamepad));
    const char* name = SDL_GetGamepadName(gamepad);
    d.name = name != nullptr && name[0] != '\0' ? name : "Unknown gamepad";
    for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; ++b) {
        if (SDL_GamepadHasButton(gamepad, static_cast<SDL_GamepadButton>(b))) d.buttons |= 1U << b;
    }
    for (int a = 0; a < SDL_GAMEPAD_AXIS_COUNT; ++a) {
        if (SDL_GamepadHasAxis(gamepad, static_cast<SDL_GamepadAxis>(a))) d.axes |= 1U << a;
    }
    d.rumble = HasCapability(gamepad, SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN);
    d.trigger_rumble = HasCapability(gamepad, SDL_PROP_GAMEPAD_CAP_TRIGGER_RUMBLE_BOOLEAN);
    emit(connection);
}

void SdlGamepadManager::emit_state(std::uint32_t id, SDL_Gamepad* gamepad) {
    for (int a = 0; a < SDL_GAMEPAD_AXIS_COUNT; ++a) {
        const auto axis = static_cast<SDL_GamepadAxis>(a);
        if (SDL_GamepadHasAxis(gamepad, axis)) {
            emit(GamepadAxisEvent{id, static_cast<std::uint8_t>(a), SDL_GetGamepadAxis(gamepad, axis)});
        }
    }
    for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; ++b) {
        const auto button = static_cast<SDL_GamepadButton>(b);
        if (SDL_GamepadHasButton(gamepad, button)) {
            emit(GamepadButtonEvent{id, static_cast<std::uint8_t>(b), SDL_GetGamepadButton(gamepad, button)});
        }
    }
}

void SdlGamepadManager::emit(GamepadPayload payload) {
    if (emit_ != nullptr) emit_(context_, GamepadEvent{SDL_GetTicksNS(), std::move(payload)});
}

bool RumbleGamepad(std::int64_t instance_id, const GamepadRumble& motors, std::string* error) {
    std::string handles, triggers;
    bool found = false;
    SDL_LockJoysticks();
    SDL_Gamepad* gamepad =
        ValidId(instance_id) ? SDL_GetGamepadFromID(static_cast<SDL_JoystickID>(instance_id)) : nullptr;
    if (gamepad != nullptr) {
        found = true;
        if (!SDL_RumbleGamepad(gamepad, motors.low, motors.high, kRumbleHoldMs)) handles = SdlMessage();
        if (HasCapability(gamepad, SDL_PROP_GAMEPAD_CAP_TRIGGER_RUMBLE_BOOLEAN) &&
            !SDL_RumbleGamepadTriggers(gamepad, motors.left_trigger, motors.right_trigger, kRumbleHoldMs)) {
            triggers = SdlMessage();
        }
    }
    SDL_UnlockJoysticks();
    std::string message;
    if (!found) {
        message = "the gamepad is not open";
    } else {
        if (!handles.empty()) message = "handles: " + handles;
        if (!triggers.empty()) message += (message.empty() ? "triggers: " : "; triggers: ") + triggers;
    }
    if (error != nullptr) *error = message;
    return message.empty();
}

}
