// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_PLATFORM_EVENTS_H_
#define NIGHTCAP_PLATFORM_EVENTS_H_

#include <cstdint>
#include <string>
#include <variant>

#include "nightcap/platform/gamepad.h"

union SDL_Event;
struct SDL_Window;

namespace nightcap::platform {

struct QuitEvent {};

// Logical units are the client's points; pixels are the drawable.
struct WindowResizedEvent {
  int logical_width = 0;
  int logical_height = 0;
  int pixel_width = 0;
  int pixel_height = 0;
  float display_scale = 1.0F;
};

struct WindowFocusEvent {
  bool focused = false;
};

struct KeyEvent {
  bool pressed = false;
  bool repeat = false;
  std::uint32_t scancode = 0;
  std::uint32_t keycode = 0;
  std::uint32_t modifiers = 0;
};

struct TextInputEvent {
  std::string text;
};

struct TextEditingEvent {
  std::string text;
  int start = 0;
  int length = 0;
};

struct MouseMotionEvent {
  float x = 0.0f;
  float y = 0.0f;
  float delta_x = 0.0f;
  float delta_y = 0.0f;
  std::uint32_t buttons = 0;
  // In relative mouse mode x and y mean nothing: X11 reports zeroes, Wayland a
  // position that sums the deltas and can leave the window.
  bool relative = false;
};

struct MouseButtonEvent {
  bool pressed = false;
  std::uint8_t button = 0;
  std::uint8_t clicks = 0;
  float x = 0.0f;
  float y = 0.0f;
  bool relative = false;
};

struct MouseWheelEvent {
  float delta_x = 0.0f;
  float delta_y = 0.0f;
  float mouse_x = 0.0f;
  float mouse_y = 0.0f;
  bool relative = false;
};

using PlatformEventPayload =
    std::variant<QuitEvent, WindowResizedEvent, WindowFocusEvent, KeyEvent, TextInputEvent, TextEditingEvent,
                 MouseMotionEvent, MouseButtonEvent, MouseWheelEvent, GamepadConnectionEvent, GamepadAxisEvent,
                 GamepadButtonEvent>;

struct PlatformEvent {
  std::uint64_t timestamp_ns = 0;
  PlatformEventPayload payload = QuitEvent{};
};

// False for events outside this set; keeps neither argument.
bool ConvertSdlEvent(SDL_Window* window, const SDL_Event& source, PlatformEvent* destination);

}

#endif  // NIGHTCAP_PLATFORM_EVENTS_H_
