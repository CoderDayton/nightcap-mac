// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// GameController over the gamepads SDL reports: GCController with an extended
// gamepad whose buttons, triggers, sticks and d-pad carry values and handlers.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "input/gamecontroller.h"
#include "fnd.h"
#include "nightcap/darwin/dispatch.h"
#include "nightcap/darwin/foundation.h"

namespace nightcap::darwin {
namespace {

using namespace fnd;

// SDL's standardized gamepad numbering.
enum Button {
    kSouth = 0,
    kEast = 1,
    kWest = 2,
    kNorth = 3,
    kBack = 4,
    kHome = 5,
    kStart = 6,
    kLeftStick = 7,
    kRightStick = 8,
    kLeftShoulder = 9,
    kRightShoulder = 10,
    kDpadUp = 11,
    kDpadDown = 12,
    kDpadLeft = 13,
    kDpadRight = 14
};
enum Axis { kLeftX = 0, kLeftY = 1, kRightX = 2, kRightY = 3, kLeftTrigger = 4, kRightTrigger = 5 };

// One record serves every class here; parts holds the retained children by getter name.
struct Input {
    Id gamepad = nullptr;
    Id value_handler = nullptr;
    Id pressed_handler = nullptr;
    double value = 0, x = 0, y = 0;
    double raw_x = 0, raw_y = 0;  // a stick's position before the deadzone
    bool pressed = false;
    bool analog = false;
    std::map<std::string, Id> parts;
    std::int64_t instance = 0;
    // Not updated on remap: a held button must release the element it pressed.
    platform::GamepadFamily family = platform::GamepadFamily::kUnknown;
    std::string name;
    std::int64_t player = -1;

    ~Input() {
        for (Id block : {value_handler, pressed_handler}) {
            if (block != nullptr) block_release(block);
        }
        for (auto& entry : parts) objc::release(entry.second);
    }
};

Class g_controller, g_extended, g_pad, g_button, g_axis;
Class g_physical_input_profile, g_controller_element;
std::atomic<bool> g_should_monitor_background_events{false};
std::mutex g_lock;
// SDL polling and GameController.controllers can both drain the event queue.
// Serialize all state mutations and snapshots; callbacks may query controllers
// recursively while a connect/disconnect notification is being delivered.
std::recursive_mutex g_flush_lock;
std::vector<platform::GamepadEvent> g_queue;
std::vector<Id> g_controllers;

Input& in(Id self) {
    void*& slot = state_slot(self);
    if (slot == nullptr) slot = new Input;
    return *static_cast<Input*>(slot);
}
void input_dealloc(Id self, Sel) {
    delete static_cast<Input*>(state_slot(self));
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

Id part(Id self, const char* name) {
    Input& input = in(self);
    const auto found = input.parts.find(name);
    return found == input.parts.end() ? nullptr : found->second;
}
Id part_get(Id self, Sel selector) { return part(self, selector); }

void replace_block(Id& slot, Id block) {
    Id copy = block != nullptr ? static_cast<Id>(block_copy(block)) : nullptr;
    if (slot != nullptr) block_release(slot);
    slot = copy;
}
void set_value_handler(Id self, Sel, Id block) { replace_block(in(self).value_handler, block); }
void set_pressed_handler(Id self, Sel, Id block) { replace_block(in(self).pressed_handler, block); }
float get_value(Id self, Sel) { return static_cast<float>(in(self).value); }
signed char get_pressed(Id self, Sel) { return in(self).pressed ? 1 : 0; }

Id make_element(Class cls, Id gamepad, bool analog = false) {
    Id element = cmsg(cls, "new");
    Input& input = in(element);
    input.gamepad = gamepad;
    input.analog = analog;
    return element;
}

Id make_pad(Id gamepad, bool analog = false) {
    Id pad = make_element(g_pad, gamepad, analog);
    Input& input = in(pad);
    for (const char* name : {"xAxis", "yAxis"}) input.parts[name] = make_element(g_axis, gamepad, true);
    for (const char* name : {"up", "down", "left", "right"}) input.parts[name] = make_element(g_button, gamepad);
    return pad;
}

void store_profile(Id pad);

Id make_gamepad() {
    Id pad = cmsg(g_extended, "new");
    Input& input = in(pad);
    input.gamepad = pad;
    for (const char* name :
         {"buttonA", "buttonB", "buttonX", "buttonY", "buttonHome", "buttonMenu", "buttonOptions", "leftShoulder",
          "rightShoulder", "leftTrigger", "rightTrigger", "leftThumbstickButton", "rightThumbstickButton"}) {
        const bool analog = name == std::string_view("leftTrigger") || name == std::string_view("rightTrigger");
        input.parts[name] = make_element(g_button, pad, analog);
    }
    input.parts["dpad"] = make_pad(pad);
    input.parts["leftThumbstick"] = make_pad(pad, true);
    input.parts["rightThumbstick"] = make_pad(pad, true);
    store_profile(pad);
    return pad;
}

void call_gamepad_handler(Id pad, Id element) {
    Input& input = in(pad);
    if (input.value_handler != nullptr) call_block<void, Id, Id>(input.value_handler, pad, element);
}

// Sets a button and tells its handlers; false when nothing changed.
bool set_button(Id button, double value, bool pressed) {
    Input& input = in(button);
    if (input.value == value && input.pressed == pressed) return false;
    const bool pressed_changed = input.pressed != pressed;
    input.value = value;
    input.pressed = pressed;
    if (input.value_handler != nullptr)
        call_block<void, Id, float, signed char>(input.value_handler, button, static_cast<float>(value), pressed);
    if (pressed_changed && input.pressed_handler != nullptr) {
        call_block<void, Id, float, signed char>(input.pressed_handler, button, static_cast<float>(value), pressed);
    }
    return true;
}

// Moves a direction pad to x, y (y up) and updates its four direction buttons.
void set_pad(Id pad, double x, double y) {
    Input& input = in(pad);
    set_button(part(pad, "up"), std::max(y, 0.0), y > 0.5);
    set_button(part(pad, "down"), std::max(-y, 0.0), y < -0.5);
    set_button(part(pad, "left"), std::max(-x, 0.0), x < -0.5);
    set_button(part(pad, "right"), std::max(x, 0.0), x > 0.5);
    input.x = x;
    input.y = y;
    for (const auto& [name, value] : {std::pair<const char*, double>{"xAxis", x}, {"yAxis", y}}) {
        Input& axis = in(part(pad, name));
        if (axis.value == value) continue;
        axis.value = value;
        if (axis.value_handler != nullptr)
            call_block<void, Id, float>(axis.value_handler, part(pad, name), static_cast<float>(value));
    }
    if (input.value_handler != nullptr)
        call_block<void, Id, float, float>(input.value_handler, pad, static_cast<float>(x), static_cast<float>(y));
}

double axis_value(std::int16_t raw) { return std::clamp(raw / 32767.0, -1.0, 1.0); }

std::atomic<double> g_stick_deadzone{0.0};

std::pair<double, double> past_deadzone(double x, double y) {
    const double deadzone = g_stick_deadzone.load(std::memory_order_relaxed);
    if (deadzone <= 0) return {x, y};
    const double length = std::hypot(x, y);
    if (length <= deadzone) return {0.0, 0.0};
    // A square-gated stick reaches past radius 1 in the corners; capping the
    // radius would cut a full diagonal to 71% on each axis.
    const double scale = (length - deadzone) / ((1.0 - deadzone) * length);
    return {std::clamp(x * scale, -1.0, 1.0), std::clamp(y * scale, -1.0, 1.0)};
}

// Switch pads print A east, B south, X north, Y west; the client wants the printed letter.
const char* button_name(int button, platform::GamepadFamily family) {
    if (family == platform::GamepadFamily::kNintendoSwitch) {
        switch (button) {
        case kEast: return "buttonA";
        case kSouth: return "buttonB";
        case kNorth: return "buttonX";
        case kWest: return "buttonY";
        default: break;
        }
    }
    switch (button) {
    case kSouth: return "buttonA";
    case kEast: return "buttonB";
    case kWest: return "buttonX";
    case kNorth: return "buttonY";
    case kStart: return "buttonMenu";
    case kBack: return "buttonOptions";
    case kHome: return "buttonHome";
    case kLeftStick: return "leftThumbstickButton";
    case kRightStick: return "rightThumbstickButton";
    case kLeftShoulder: return "leftShoulder";
    case kRightShoulder: return "rightShoulder";
    default: return nullptr;
    }
}

Id controller_for(std::int64_t instance) {
    for (Id controller : g_controllers) {
        if (in(controller).instance == instance) return controller;
    }
    return nullptr;
}

void post(const char* name, Id controller) {
    Id center = cmsg(g_classes.notification_center, "defaultCenter");
    msg<void>(center, "postNotificationName:object:", constant_string(name), controller);
}

enum Motor : unsigned { kLowMotor = 1, kHighMotor = 2, kLeftTriggerMotor = 4, kRightTriggerMotor = 8 };
constexpr unsigned kHandleMotors = kLowMotor | kHighMotor, kTriggerMotors = kLeftTriggerMotor | kRightTriggerMotor;
constexpr std::int64_t kStoppedByDisconnect = 6;

struct Haptics {
    std::int64_t instance = 0;
    bool triggers = false;
};
struct Engine {
    std::int64_t instance = 0;
    unsigned motors = 0;
    bool running = false;
    Id stopped_handler = nullptr;
    Id reset_handler = nullptr;
};
struct Player {
    Id engine = nullptr;
    double base = 0;
    double control = 1;
    bool playing = false;
};
struct HapticValue {
    std::string parameter;
    double value = 0;
};
struct HapticEvent {
    bool continuous = false;
    double intensity = 1;
};
struct HapticPattern {
    double intensity = 0;
};

Class g_haptics, g_engine, g_player, g_event_parameter, g_dynamic_parameter, g_event, g_pattern;
std::mutex g_haptics_lock;
std::set<std::int64_t> g_rumble_pads;
std::vector<Id> g_engines, g_players;
std::map<std::int64_t, platform::GamepadRumble> g_rumble_sent;
std::map<std::int64_t, std::chrono::steady_clock::time_point> g_rumble_sent_at;
std::set<std::int64_t> g_rumble_failed;
constexpr std::chrono::seconds kRumbleRefresh{30};
gc::RumbleSink g_rumble_sink = nullptr;

template <typename T>
void dealloc_state(Id self, Sel) {
    delete state<T>(self);
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

double unit(double value) { return std::isnan(value) ? 0.0 : std::clamp(value, 0.0, 1.0); }
std::uint16_t motor_level(double value) {
    const double level = unit(value);
    return static_cast<std::uint16_t>(std::lround(level * 65535.0));
}

unsigned motors_of(Id locality) {
    if (locality == nullptr) return 0;
    const std::string name = utf8_of(locality);
    if (name == "GCHapticsLocalityDefault" || name == "GCHapticsLocalityHandles") return kHandleMotors;
    if (name == "GCHapticsLocalityLeftHandle") return kLowMotor;
    if (name == "GCHapticsLocalityRightHandle") return kHighMotor;
    if (name == "GCHapticsLocalityTriggers") return kTriggerMotors;
    if (name == "GCHapticsLocalityLeftTrigger") return kLeftTriggerMotor;
    if (name == "GCHapticsLocalityRightTrigger") return kRightTriggerMotor;
    return 0;
}

void deliver_rumble_locked(std::int64_t instance, const platform::GamepadRumble& motors,
                           std::chrono::steady_clock::time_point now);

void send_rumble_locked(std::int64_t instance) {
    if (!g_rumble_pads.contains(instance)) return;
    double level[4] = {};
    for (Id player : g_players) {
        const Player& p = *state<Player>(player);
        const Engine& engine = *state<Engine>(p.engine);
        if (!p.playing || !engine.running || engine.instance != instance) continue;
        const double value = unit(p.base * p.control);
        for (int motor = 0; motor < 4; ++motor) {
            if ((engine.motors & (1u << motor)) != 0) level[motor] = std::max(level[motor], value);
        }
    }
    const platform::GamepadRumble motors{
        motor_level(level[0]), motor_level(level[1]), motor_level(level[2]), motor_level(level[3])};
    const auto sent = g_rumble_sent.find(instance);
    const bool same = sent != g_rumble_sent.end() ? motors == sent->second : motors == platform::GamepadRumble{};
    if (same && !g_rumble_failed.contains(instance)) return;
    deliver_rumble_locked(instance, motors, std::chrono::steady_clock::now());
}

void deliver_rumble_locked(std::int64_t instance, const platform::GamepadRumble& motors,
                           std::chrono::steady_clock::time_point now) {
    g_rumble_sent[instance] = motors;
    g_rumble_sent_at[instance] = now;
    if (g_rumble_sink == nullptr) return;
    std::string error;
    if (!g_rumble_sink(instance, motors, &error)) {
        if (g_rumble_failed.insert(instance).second) {
            std::fprintf(stderr, "[nightcap] gamepad %lld: rumble failed: %s\n", static_cast<long long>(instance),
                         error.c_str());
        }
    } else if (g_rumble_failed.erase(instance) != 0) {
        std::fprintf(stderr, "[nightcap] gamepad %lld: rumble works again\n", static_cast<long long>(instance));
    }
}

void clear_error(Id* error) {
    if (error != nullptr) *error = nullptr;
}

Id haptics_localities(Id self, Sel) {
    std::vector<Id> names;
    for (const char* name :
         {"GCHapticsLocalityDefault", "GCHapticsLocalityHandles", "GCHapticsLocalityLeftHandle",
          "GCHapticsLocalityRightHandle"}) {
        names.push_back(constant_string(name));
    }
    if (state<Haptics>(self)->triggers) {
        for (const char* name :
             {"GCHapticsLocalityTriggers", "GCHapticsLocalityLeftTrigger", "GCHapticsLocalityRightTrigger"}) {
            names.push_back(constant_string(name));
        }
    }
    return cmsg(g_classes.set, "setWithArray:", array_from(names));
}

Id haptics_create_engine(Id self, Sel, Id locality) {
    const Haptics& haptics = *state<Haptics>(self);
    const unsigned motors = motors_of(locality);
    if (motors == 0 || ((motors & kTriggerMotors) != 0 && !haptics.triggers)) return nullptr;
    const std::lock_guard guard(g_haptics_lock);
    if (!g_rumble_pads.contains(haptics.instance)) return nullptr;
    Id engine = make_instance(g_engine);
    state_slot(engine) = new Engine{haptics.instance, motors};
    g_engines.push_back(engine);
    return keep(engine);
}

Id engine_init(Id self, Sel) {
    if (state<Engine>(self) == nullptr) state_slot(self) = new Engine;
    return self;
}
Id engine_init_error(Id self, Sel selector, Id* error) {
    clear_error(error);
    return engine_init(self, selector);
}

void stop_players_locked(Id engine) {
    for (Id player : g_players) {
        Player& p = *state<Player>(player);
        if (p.engine == engine) p.playing = false;
    }
}

signed char engine_start(Id self, Sel, Id* error) {
    clear_error(error);
    const std::lock_guard guard(g_haptics_lock);
    Engine& engine = *state<Engine>(self);
    engine.running = g_rumble_pads.contains(engine.instance);
    send_rumble_locked(engine.instance);
    return 1;
}

void engine_stop(Id self, Sel, Id completion) {
    {
        const std::lock_guard guard(g_haptics_lock);
        Engine& engine = *state<Engine>(self);
        engine.running = false;
        stop_players_locked(self);
        send_rumble_locked(engine.instance);
    }
    if (completion != nullptr) call_block<void, Id>(completion, nullptr);
}

void replace_block_locked(Id Engine::* slot, Id self, Id block) {
    Id copy = block != nullptr ? static_cast<Id>(block_copy(block)) : nullptr;
    Id old = nullptr;
    {
        const std::lock_guard guard(g_haptics_lock);
        old = std::exchange(state<Engine>(self)->*slot, copy);
    }
    if (old != nullptr) block_release(old);
}
void engine_set_stopped_handler(Id self, Sel, Id block) { replace_block_locked(&Engine::stopped_handler, self, block); }
void engine_set_reset_handler(Id self, Sel, Id block) { replace_block_locked(&Engine::reset_handler, self, block); }

Id engine_create_player(Id self, Sel, Id pattern, Id* error) {
    clear_error(error);
    if (!is_kind(pattern, g_pattern) || state<HapticPattern>(pattern) == nullptr) {
        std::fputs("[nightcap] haptics: a player needs a CHHapticPattern\n", stderr);
        return nullptr;
    }
    Id player = make_instance(g_player);
    state_slot(player) = new Player{objc::retain(self), state<HapticPattern>(pattern)->intensity};
    const std::lock_guard guard(g_haptics_lock);
    g_players.push_back(player);
    return keep(player);
}

void engine_dealloc(Id self, Sel selector) {
    Engine* engine = state<Engine>(self);
    {
        const std::lock_guard guard(g_haptics_lock);
        g_engines.erase(std::remove(g_engines.begin(), g_engines.end(), self), g_engines.end());
    }
    if (engine != nullptr) {
        for (Id block : {engine->stopped_handler, engine->reset_handler}) {
            if (block != nullptr) block_release(block);
        }
    }
    dealloc_state<Engine>(self, selector);
}

signed char player_set_playing(Id self, bool playing) {
    const std::lock_guard guard(g_haptics_lock);
    Player& player = *state<Player>(self);
    player.playing = playing;
    send_rumble_locked(state<Engine>(player.engine)->instance);
    return 1;
}
signed char player_start(Id self, Sel, double, Id* error) {
    clear_error(error);
    return player_set_playing(self, true);
}
signed char player_stop(Id self, Sel, double, Id* error) {
    clear_error(error);
    return player_set_playing(self, false);
}
signed char player_cancel(Id self, Sel, Id* error) {
    clear_error(error);
    return player_set_playing(self, false);
}

signed char player_send(Id self, Sel, Id parameters, double, Id* error) {
    clear_error(error);
    const std::vector<Id>* items = array_items(parameters);
    if (items == nullptr) return 0;
    const std::lock_guard guard(g_haptics_lock);
    Player& player = *state<Player>(self);
    for (Id item : *items) {
        const HapticValue* value = is_kind(item, g_dynamic_parameter) ? state<HapticValue>(item) : nullptr;
        if (value != nullptr && value->parameter == "CHHapticDynamicParameterIDHapticIntensityControl")
            player.control = unit(value->value);
    }
    send_rumble_locked(state<Engine>(player.engine)->instance);
    return 1;
}

void player_dealloc(Id self, Sel selector) {
    Id engine = state<Player>(self)->engine;
    {
        const std::lock_guard guard(g_haptics_lock);
        g_players.erase(std::remove(g_players.begin(), g_players.end(), self), g_players.end());
        send_rumble_locked(state<Engine>(engine)->instance);
    }
    dealloc_state<Player>(self, selector);
    objc::release(engine);
}

Id event_parameter_init(Id self, Sel, Id parameter, float value) {
    state_slot(self) = new HapticValue{parameter != nullptr ? utf8_of(parameter) : std::string(), value};
    return self;
}
Id dynamic_parameter_init(Id self, Sel, Id parameter, float value, double) {
    state_slot(self) = new HapticValue{parameter != nullptr ? utf8_of(parameter) : std::string(), value};
    return self;
}
float parameter_value(Id self, Sel) { return static_cast<float>(state<HapticValue>(self)->value); }

Id event_init(Id self, Sel, Id type, Id parameters, double, double) {
    auto* event = new HapticEvent{type != nullptr && utf8_of(type) == "CHHapticEventTypeHapticContinuous"};
    if (const std::vector<Id>* items = array_items(parameters)) {
        for (Id item : *items) {
            const HapticValue* value = is_kind(item, g_event_parameter) ? state<HapticValue>(item) : nullptr;
            if (value != nullptr && value->parameter == "CHHapticEventParameterIDHapticIntensity")
                event->intensity = unit(value->value);
        }
    }
    state_slot(self) = event;
    return self;
}

Id pattern_init(Id self, Sel, Id events, Id, Id* error) {
    clear_error(error);
    auto* pattern = new HapticPattern;
    if (const std::vector<Id>* items = array_items(events)) {
        for (Id item : *items) {
            const HapticEvent* event = is_kind(item, g_event) ? state<HapticEvent>(item) : nullptr;
            if (event != nullptr && event->continuous)
                pattern->intensity = std::max(pattern->intensity, event->intensity);
        }
    }
    state_slot(self) = pattern;
    return self;
}

Id controller_haptics(Id self, Sel) { return part(self, "haptics"); }

Id make_haptics(const platform::GamepadConnectionEvent& event) {
    Id haptics = make_instance(g_haptics);
    state_slot(haptics) = new Haptics{event.instance_id, event.descriptor.trigger_rumble};
    return haptics;
}

void stop_rumble_of(std::int64_t instance) {
    std::vector<Id> handlers;
    {
        const std::lock_guard guard(g_haptics_lock);
        if (g_rumble_pads.erase(instance) == 0) return;
        g_rumble_sent.erase(instance);
        g_rumble_sent_at.erase(instance);
        g_rumble_failed.erase(instance);
        for (Id engine : g_engines) {
            Engine& e = *state<Engine>(engine);
            if (e.instance != instance || !e.running) continue;
            e.running = false;
            stop_players_locked(engine);
            if (e.stopped_handler != nullptr) handlers.push_back(static_cast<Id>(block_copy(e.stopped_handler)));
        }
    }
    for (Id handler : handlers) {
        call_block<void, std::int64_t>(handler, kStoppedByDisconnect);
        block_release(handler);
    }
}

void apply_connection(const platform::GamepadConnectionEvent& event) {
    Id existing = controller_for(event.instance_id);
    if (!event.connected) {
        if (existing == nullptr) return;
        stop_rumble_of(event.instance_id);
        g_controllers.erase(std::remove(g_controllers.begin(), g_controllers.end(), existing), g_controllers.end());
        post("GCControllerDidDisconnectNotification", existing);
        objc::release(existing);
        return;
    }
    if (existing != nullptr) return;
    Id controller = cmsg(g_controller, "new");
    Input& input = in(controller);
    input.instance = event.instance_id;
    input.family = event.descriptor.family;
    input.name = event.descriptor.name;
    input.parts["extendedGamepad"] = make_gamepad();
    if (event.descriptor.rumble) {
        input.parts["haptics"] = make_haptics(event);
        const std::lock_guard guard(g_haptics_lock);
        g_rumble_pads.insert(event.instance_id);
    }
    g_controllers.push_back(controller);
    post("GCControllerDidConnectNotification", controller);
}

void apply_button(const platform::GamepadButtonEvent& event) {
    Id controller = controller_for(event.instance_id);
    if (controller == nullptr) return;
    Id pad = part(controller, "extendedGamepad");
    const int button = event.button;
    const double value = event.pressed ? 1.0 : 0.0;
    if (button >= kDpadUp && button <= kDpadRight) {
        Id dpad = part(pad, "dpad");
        const auto held = [&](const char* direction, int which) {
            return button == which ? value : in(part(dpad, direction)).value;
        };
        const double up = held("up", kDpadUp), down = held("down", kDpadDown);
        const double left = held("left", kDpadLeft), right = held("right", kDpadRight);
        set_pad(dpad, right - left, up - down);
        call_gamepad_handler(pad, dpad);
        return;
    }
    const char* name = button_name(button, in(controller).family);
    if (name == nullptr) return;
    Id element = part(pad, name);
    if (!set_button(element, value, event.pressed)) return;
    call_gamepad_handler(pad, element);
    Id paused = in(controller).value_handler;
    if (button == kStart && event.pressed && paused != nullptr) call_block<void, Id>(paused, controller);
}

void apply_axis(const platform::GamepadAxisEvent& event) {
    Id controller = controller_for(event.instance_id);
    if (controller == nullptr) return;
    Id pad = part(controller, "extendedGamepad");
    const double value = axis_value(event.value);
    if (event.axis == kLeftTrigger || event.axis == kRightTrigger) {
        Id element = part(pad, event.axis == kLeftTrigger ? "leftTrigger" : "rightTrigger");
        const double trigger = std::max(value, 0.0);
        if (set_button(element, trigger, trigger > 0.5)) call_gamepad_handler(pad, element);
        return;
    }
    const bool left = event.axis == kLeftX || event.axis == kLeftY;
    Id stick = part(pad, left ? "leftThumbstick" : "rightThumbstick");
    Input& state = in(stick);
    const bool horizontal = event.axis == kLeftX || event.axis == kRightX;
    if (horizontal) {
        state.raw_x = value;
    } else {
        state.raw_y = -value;
    }
    const auto [x, y] = past_deadzone(state.raw_x, state.raw_y);
    if (x == state.x && y == state.y) return;
    set_pad(stick, x, y);
    call_gamepad_handler(pad, stick);
}

Id controllers_list(Id, Sel) {
    const std::lock_guard state_guard(g_flush_lock);
    gc::flush();
    return array_from(g_controllers);
}
Id vendor_name(Id self, Sel) { return keep(new_string_utf8(in(self).name)); }

signed char element_is_analog(Id self, Sel) { return in(self).analog ? 1 : 0; }
signed char element_is_bound_to_system_gesture(Id, Sel) { return 0; }

const char* product_category_name(platform::GamepadFamily family) {
    switch (family) {
    case platform::GamepadFamily::kXbox: return "Xbox One";
    case platform::GamepadFamily::kPlayStation4: return "DualShock 4";
    case platform::GamepadFamily::kPlayStation5: return "DualSense";
    case platform::GamepadFamily::kUnknown:
    case platform::GamepadFamily::kNintendoSwitch: return "HID";
    }
    return "HID";
}

Id product_category(Id self, Sel) { return keep(new_string_utf8(product_category_name(in(self).family))); }
Id physical_input_profile(Id self, Sel) { return part(self, "extendedGamepad"); }

std::vector<std::pair<Id, Id>> profile_button_entries(Id self) {
    std::vector<std::pair<Id, Id>> entries;
    for (const auto& [name, property] :
         {std::pair<const char*, const char*>{"Button A", "buttonA"},
          {"Button B", "buttonB"},
          {"Button X", "buttonX"},
          {"Button Y", "buttonY"},
          {"Button Home", "buttonHome"},
          {"Button Menu", "buttonMenu"},
          {"Button Options", "buttonOptions"},
          {"Left Shoulder", "leftShoulder"},
          {"Right Shoulder", "rightShoulder"},
          {"Left Trigger", "leftTrigger"},
          {"Right Trigger", "rightTrigger"},
          {"Left Thumbstick Button", "leftThumbstickButton"},
          {"Right Thumbstick Button", "rightThumbstickButton"}}) {
        if (Id element = part(self, property); element != nullptr) entries.emplace_back(constant_string(name), element);
    }
    // The client's SDL builds a pad's d-pad from these four buttons, not the "Direction Pad" element,
    // so without them it sees no d-pad even though the direction pad tracks every press.
    if (Id dpad = part(self, "dpad"); dpad != nullptr) {
        for (const auto& [name, property] :
             {std::pair<const char*, const char*>{"Direction Pad Up", "up"},
              {"Direction Pad Down", "down"},
              {"Direction Pad Left", "left"},
              {"Direction Pad Right", "right"}}) {
            if (Id element = part(dpad, property); element != nullptr)
                entries.emplace_back(constant_string(name), element);
        }
    }
    return entries;
}

std::vector<std::pair<Id, Id>> profile_dpad_entries(Id self) {
    std::vector<std::pair<Id, Id>> entries;
    for (const auto& [name, property] :
         {std::pair<const char*, const char*>{"Direction Pad", "dpad"},
          {"Left Thumbstick", "leftThumbstick"},
          {"Right Thumbstick", "rightThumbstick"}}) {
        if (Id element = part(self, property); element != nullptr) entries.emplace_back(constant_string(name), element);
    }
    return entries;
}

std::vector<std::pair<Id, Id>> profile_axis_entries(Id self) {
    std::vector<std::pair<Id, Id>> entries;
    for (const auto& [dpad_name, dpad_property] :
         {std::pair<const char*, const char*>{"Left Thumbstick", "leftThumbstick"},
          {"Right Thumbstick", "rightThumbstick"}}) {
        Id dpad = part(self, dpad_property);
        if (dpad == nullptr) continue;
        for (const auto& [axis_name, axis_property] :
             {std::pair<const char*, const char*>{"X Axis", "xAxis"}, {"Y Axis", "yAxis"}}) {
            Id axis = part(dpad, axis_property);
            if (axis != nullptr) {
                const std::string name = std::string(dpad_name) + " " + axis_name;
                entries.emplace_back(constant_string(name.c_str()), axis);
            }
        }
    }
    return entries;
}

// The client may read these every frame, so a gamepad builds them once; parts keeps them under names no getter has.
void store_profile(Id pad) {
    Input& input = in(pad);
    const auto buttons = profile_button_entries(pad);
    const auto dpads = profile_dpad_entries(pad);
    const auto axes = profile_axis_entries(pad);
    auto elements = buttons;
    elements.insert(elements.end(), dpads.begin(), dpads.end());
    elements.insert(elements.end(), axes.begin(), axes.end());
    input.parts["#buttons"] = new_dictionary_from(buttons);
    input.parts["#dpads"] = new_dictionary_from(dpads);
    input.parts["#axes"] = new_dictionary_from(axes);
    input.parts["#elements"] = new_dictionary_from(elements);
}

Id profile_buttons(Id self, Sel) { return part(self, "#buttons"); }
Id profile_dpads(Id self, Sel) { return part(self, "#dpads"); }
Id profile_axes(Id self, Sel) { return part(self, "#axes"); }
Id profile_elements(Id self, Sel) { return part(self, "#elements"); }
Id profile_element_for_key(Id self, Sel, Id key) { return msg(part(self, "#elements"), "objectForKey:", key); }

signed char should_monitor_background_events(Id, Sel) {
    return g_should_monitor_background_events.load(std::memory_order_relaxed) ? 1 : 0;
}
void set_should_monitor_background_events(Id, Sel, signed char enabled) {
    g_should_monitor_background_events.store(enabled != 0, std::memory_order_relaxed);
}

std::int64_t player_index(Id self, Sel) { return in(self).player; }
void set_player_index(Id self, Sel, std::int64_t index) { in(self).player = index; }
// The legacy pause handler runs when the menu button goes down; it shares the value handler slot.
void set_paused_handler(Id self, Sel, Id block) { replace_block(in(self).value_handler, block); }

}  // namespace

void set_stick_deadzone(double fraction) {
    g_stick_deadzone.store(std::isfinite(fraction) ? std::clamp(fraction, 0.0, 0.5) : 0.0, std::memory_order_relaxed);
}

namespace gc {

void push(const platform::GamepadEvent& event) {
    const std::lock_guard guard(g_lock);
    g_queue.push_back(event);
}

void refresh_rumble(std::chrono::steady_clock::time_point now) {
    const std::lock_guard guard(g_haptics_lock);
    std::vector<std::pair<std::int64_t, platform::GamepadRumble>> held;
    for (const auto& [instance, motors] : g_rumble_sent) {
        const auto at = g_rumble_sent_at.find(instance);
        const bool due = at != g_rumble_sent_at.end() && now - at->second >= kRumbleRefresh;
        if (due && (motors != platform::GamepadRumble{} || g_rumble_failed.contains(instance))) {
            held.emplace_back(instance, motors);
        }
    }
    for (const auto& [instance, motors] : held) deliver_rumble_locked(instance, motors, now);
}

void set_rumble_sink(RumbleSink sink) {
    const std::lock_guard guard(g_haptics_lock);
    g_rumble_sink = sink;
}

void flush() {
    const std::lock_guard state_guard(g_flush_lock);
    std::vector<platform::GamepadEvent> events;
    {
        const std::lock_guard guard(g_lock);
        events.swap(g_queue);
    }
    for (const platform::GamepadEvent& event : events) {
        if (const auto* connection = std::get_if<platform::GamepadConnectionEvent>(&event.payload))
            apply_connection(*connection);
        else if (const auto* button = std::get_if<platform::GamepadButtonEvent>(&event.payload))
            apply_button(*button);
        else if (const auto* axis = std::get_if<platform::GamepadAxisEvent>(&event.payload))
            apply_axis(*axis);
    }
    refresh_rumble(std::chrono::steady_clock::now());
}

}

namespace fnd {

void define_gamecontroller() {
    const auto base = [](const char* name) {
        Builder builder(name, &objc::g_nsobject_class);
        builder.ivar("_impl").method("dealloc", input_dealloc);
        add_missing_fallback(builder);
        return builder;
    };

    Builder physical_profile("GCPhysicalInputProfile", &objc::g_nsobject_class);
    physical_profile.method("buttons", profile_buttons)
        .method("elements", profile_elements)
        .method("axes", profile_axes)
        .method("dpads", profile_dpads)
        .method("objectForKeyedSubscript:", profile_element_for_key);
    add_missing_fallback(physical_profile);
    g_physical_input_profile = physical_profile.finish();
    Builder controller_element("GCControllerElement", &objc::g_nsobject_class);
    controller_element.method("isAnalog", element_is_analog)
        .method("isBoundToSystemGesture", element_is_bound_to_system_gesture);
    add_missing_fallback(controller_element);
    g_controller_element = controller_element.finish();

    const auto derived = [](const char* name, Class super) {
        Builder builder(name, super);
        builder.ivar("_impl").method("dealloc", input_dealloc);
        add_missing_fallback(builder);
        return builder;
    };

    Builder button = derived("GCControllerButtonInput", g_controller_element);
    button.method("value", get_value)
        .method("isPressed", get_pressed)
        .method("setValueChangedHandler:", set_value_handler)
        .method("setPressedChangedHandler:", set_pressed_handler);
    g_button = button.finish();

    Builder axis = derived("GCControllerAxisInput", g_controller_element);
    axis.method("value", get_value).method("setValueChangedHandler:", set_value_handler);
    g_axis = axis.finish();

    Builder pad = derived("GCControllerDirectionPad", g_controller_element);
    pad.method("xAxis", part_get)
        .method("yAxis", part_get)
        .method("up", part_get)
        .method("down", part_get)
        .method("left", part_get)
        .method("right", part_get)
        .method("setValueChangedHandler:", set_value_handler);
    g_pad = pad.finish();

    Builder extended = derived("GCExtendedGamepad", g_physical_input_profile);
    for (const char* name :
         {"buttonA", "buttonB", "buttonX", "buttonY", "buttonHome", "buttonMenu", "buttonOptions", "leftShoulder",
          "rightShoulder", "leftTrigger", "rightTrigger", "leftThumbstickButton", "rightThumbstickButton", "dpad",
          "leftThumbstick", "rightThumbstick"}) {
        extended.method(name, part_get);
    }
    extended.method("setValueChangedHandler:", set_value_handler);
    g_extended = extended.finish();

    Builder controller = base("GCController");
    controller.cmethod("controllers", controllers_list)
        .method("extendedGamepad", part_get)
        .method("vendorName", vendor_name)
        .method("productCategory", product_category)
        .method("physicalInputProfile", physical_input_profile)
        .method("playerIndex", player_index)
        .method("setPlayerIndex:", set_player_index)
        .method("setControllerPausedHandler:", set_paused_handler)
        .method("haptics", controller_haptics)
        .cmethod("shouldMonitorBackgroundEvents", should_monitor_background_events)
        .cmethod("setShouldMonitorBackgroundEvents:", set_should_monitor_background_events);
    g_controller = controller.finish();

    const auto plain = [](const char* name) {
        Builder builder(name, &objc::g_nsobject_class);
        builder.ivar("_impl");
        add_missing_fallback(builder);
        return builder;
    };
    Builder haptics = plain("GCDeviceHaptics");
    haptics.method("dealloc", dealloc_state<Haptics>)
        .method("supportedLocalities", haptics_localities)
        .method("createEngineWithLocality:", haptics_create_engine);
    g_haptics = haptics.finish();

    Builder engine = plain("CHHapticEngine");
    engine.method("dealloc", engine_dealloc)
        .method("init", engine_init)
        .method("initAndReturnError:", engine_init_error)
        .method("startAndReturnError:", engine_start)
        .method("stopWithCompletionHandler:", engine_stop)
        .method("setStoppedHandler:", engine_set_stopped_handler)
        .method("setResetHandler:", engine_set_reset_handler)
        .method("createPlayerWithPattern:error:", engine_create_player);
    g_engine = engine.finish();

    Builder player = plain("_NightcapHapticPatternPlayer");
    player.method("dealloc", player_dealloc)
        .method("startAtTime:error:", player_start)
        .method("stopAtTime:error:", player_stop)
        .method("cancelAndReturnError:", player_cancel)
        .method("sendParameters:atTime:error:", player_send);
    g_player = player.finish();

    Builder event_parameter = plain("CHHapticEventParameter");
    event_parameter.method("dealloc", dealloc_state<HapticValue>)
        .method("initWithParameterID:value:", event_parameter_init)
        .method("value", parameter_value);
    g_event_parameter = event_parameter.finish();

    Builder dynamic_parameter = plain("CHHapticDynamicParameter");
    dynamic_parameter.method("dealloc", dealloc_state<HapticValue>)
        .method("initWithParameterID:value:relativeTime:", dynamic_parameter_init)
        .method("value", parameter_value);
    g_dynamic_parameter = dynamic_parameter.finish();

    Builder event = plain("CHHapticEvent");
    event.method("dealloc", dealloc_state<HapticEvent>)
        .method("initWithEventType:parameters:relativeTime:duration:", event_init);
    g_event = event.finish();

    Builder pattern = plain("CHHapticPattern");
    pattern.method("dealloc", dealloc_state<HapticPattern>).method("initWithEvents:parameters:error:", pattern_init);
    g_pattern = pattern.finish();
}

}

}
