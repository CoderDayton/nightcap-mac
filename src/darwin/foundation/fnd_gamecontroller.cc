// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

// GameController over the gamepads SDL reports: GCController with an extended
// gamepad whose buttons, triggers, sticks and d-pad carry values and handlers.

#include <algorithm>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "../gamecontroller.h"
#include "fnd.h"
#include "nightcap/darwin/dispatch.h"

namespace nightcap::darwin {
namespace {

using namespace fnd;

// SDL's standardized gamepad numbering.
enum Button { kSouth = 0, kEast = 1, kWest = 2, kNorth = 3, kBack = 4, kStart = 6, kLeftStick = 7, kRightStick = 8,
              kLeftShoulder = 9, kRightShoulder = 10, kDpadUp = 11, kDpadDown = 12, kDpadLeft = 13, kDpadRight = 14 };
enum Axis { kLeftX = 0, kLeftY = 1, kRightX = 2, kRightY = 3, kLeftTrigger = 4, kRightTrigger = 5 };

// One record serves every class here; parts holds the retained children by getter name.
struct Input {
  Id gamepad = nullptr;
  Id value_handler = nullptr;
  Id pressed_handler = nullptr;
  double value = 0, x = 0, y = 0;
  bool pressed = false;
  std::map<std::string, Id> parts;
  std::int64_t instance = 0;
  std::string name;
  std::int64_t player = -1;

  ~Input() {
    for (Id block : {value_handler, pressed_handler}) {
      if (block != nullptr) objc::release(block);
    }
    for (auto& entry : parts) objc::release(entry.second);
  }
};

Class g_controller, g_extended, g_pad, g_button, g_axis;
std::mutex g_lock;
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
  Id copy = block != nullptr ? objc::retain(block) : nullptr;
  if (slot != nullptr) objc::release(slot);
  slot = copy;
}
void set_value_handler(Id self, Sel, Id block) { replace_block(in(self).value_handler, block); }
void set_pressed_handler(Id self, Sel, Id block) { replace_block(in(self).pressed_handler, block); }
float get_value(Id self, Sel) { return static_cast<float>(in(self).value); }
signed char get_pressed(Id self, Sel) { return in(self).pressed ? 1 : 0; }

Id make_element(Class cls, Id gamepad) {
  Id element = cmsg(cls, "new");
  in(element).gamepad = gamepad;
  return element;
}

Id make_pad(Id gamepad) {
  Id pad = make_element(g_pad, gamepad);
  Input& input = in(pad);
  for (const char* name : {"xAxis", "yAxis"}) input.parts[name] = make_element(g_axis, gamepad);
  for (const char* name : {"up", "down", "left", "right"}) input.parts[name] = make_element(g_button, gamepad);
  return pad;
}

Id make_gamepad() {
  Id pad = cmsg(g_extended, "new");
  Input& input = in(pad);
  input.gamepad = pad;
  for (const char* name : {"buttonA", "buttonB", "buttonX", "buttonY", "buttonMenu", "buttonOptions", "leftShoulder", "rightShoulder",
                           "leftTrigger", "rightTrigger", "leftThumbstickButton", "rightThumbstickButton"}) {
    input.parts[name] = make_element(g_button, pad);
  }
  for (const char* name : {"dpad", "leftThumbstick", "rightThumbstick"}) input.parts[name] = make_pad(pad);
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
  if (input.value_handler != nullptr) call_block<void, Id, float, signed char>(input.value_handler, button, static_cast<float>(value), pressed);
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
    if (axis.value_handler != nullptr) call_block<void, Id, float>(axis.value_handler, part(pad, name), static_cast<float>(value));
  }
  if (input.value_handler != nullptr) call_block<void, Id, float, float>(input.value_handler, pad, static_cast<float>(x), static_cast<float>(y));
}

double axis_value(std::int16_t raw) { return std::clamp(raw / 32767.0, -1.0, 1.0); }

const char* button_name(int button) {
  switch (button) {
    case kSouth: return "buttonA";
    case kEast: return "buttonB";
    case kWest: return "buttonX";
    case kNorth: return "buttonY";
    case kStart: return "buttonMenu";
    case kBack: return "buttonOptions";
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

void apply_connection(const platform::GamepadConnectionEvent& event) {
  Id existing = controller_for(event.instance_id);
  if (!event.connected) {
    if (existing == nullptr) return;
    g_controllers.erase(std::remove(g_controllers.begin(), g_controllers.end(), existing), g_controllers.end());
    post("GCControllerDidDisconnectNotification", existing);
    objc::release(existing);
    return;
  }
  if (existing != nullptr) return;
  Id controller = cmsg(g_controller, "new");
  Input& input = in(controller);
  input.instance = event.instance_id;
  input.name = event.descriptor.name;
  input.parts["extendedGamepad"] = make_gamepad();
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
    const auto held = [&](const char* direction, int which) { return button == which ? value : in(part(dpad, direction)).value; };
    const double up = held("up", kDpadUp), down = held("down", kDpadDown);
    const double left = held("left", kDpadLeft), right = held("right", kDpadRight);
    set_pad(dpad, right - left, up - down);
    call_gamepad_handler(pad, dpad);
    return;
  }
  const char* name = button_name(button);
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
  const Input& state = in(stick);
  const bool horizontal = event.axis == kLeftX || event.axis == kRightX;
  const double x = horizontal ? value : state.x;
  const double y = horizontal ? state.y : -value;
  if (x == state.x && y == state.y) return;
  set_pad(stick, x, y);
  call_gamepad_handler(pad, stick);
}

Id controllers_list(Id, Sel) {
  gc::flush();
  return array_from(g_controllers);
}
Id vendor_name(Id self, Sel) { return keep(new_string_utf8(in(self).name)); }
std::int64_t player_index(Id self, Sel) { return in(self).player; }
void set_player_index(Id self, Sel, std::int64_t index) { in(self).player = index; }
// The legacy pause handler runs when the menu button goes down; it shares the value handler slot.
void set_paused_handler(Id self, Sel, Id block) { replace_block(in(self).value_handler, block); }

}  // namespace

namespace gc {

void push(const platform::GamepadEvent& event) {
  const std::lock_guard guard(g_lock);
  g_queue.push_back(event);
}

void flush() {
  std::vector<platform::GamepadEvent> events;
  {
    const std::lock_guard guard(g_lock);
    events.swap(g_queue);
  }
  for (const platform::GamepadEvent& event : events) {
    if (const auto* connection = std::get_if<platform::GamepadConnectionEvent>(&event.payload)) apply_connection(*connection);
    else if (const auto* button = std::get_if<platform::GamepadButtonEvent>(&event.payload)) apply_button(*button);
    else if (const auto* axis = std::get_if<platform::GamepadAxisEvent>(&event.payload)) apply_axis(*axis);
  }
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

  Builder button = base("GCControllerButtonInput");
  button.method("value", get_value)
      .method("isPressed", get_pressed)
      .method("setValueChangedHandler:", set_value_handler)
      .method("setPressedChangedHandler:", set_pressed_handler);
  g_button = button.finish();

  Builder axis = base("GCControllerAxisInput");
  axis.method("value", get_value).method("setValueChangedHandler:", set_value_handler);
  g_axis = axis.finish();

  Builder pad = base("GCControllerDirectionPad");
  pad.method("xAxis", part_get)
      .method("yAxis", part_get)
      .method("up", part_get)
      .method("down", part_get)
      .method("left", part_get)
      .method("right", part_get)
      .method("setValueChangedHandler:", set_value_handler);
  g_pad = pad.finish();

  Builder extended = base("GCExtendedGamepad");
  for (const char* name : {"buttonA", "buttonB", "buttonX", "buttonY", "buttonMenu", "buttonOptions", "leftShoulder", "rightShoulder",
                           "leftTrigger", "rightTrigger", "leftThumbstickButton", "rightThumbstickButton", "dpad", "leftThumbstick",
                           "rightThumbstick"}) {
    extended.method(name, part_get);
  }
  extended.method("setValueChangedHandler:", set_value_handler);
  g_extended = extended.finish();

  Builder controller = base("GCController");
  controller.cmethod("controllers", controllers_list)
      .method("extendedGamepad", part_get)
      .method("vendorName", vendor_name)
      .method("playerIndex", player_index)
      .method("setPlayerIndex:", set_player_index)
      .method("setControllerPausedHandler:", set_paused_handler);
  g_controller = controller.finish();
}

}

}
