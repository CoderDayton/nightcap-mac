// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/platform/sdl_events.h"

#include <SDL3/SDL.h>

namespace nightcap::platform {
namespace {

bool SdlRelativeMode(std::uint32_t window_id) {
  SDL_Window* window = window_id != 0 ? SDL_GetWindowFromID(window_id) : nullptr;
  return window != nullptr && SDL_GetWindowRelativeMouseMode(window);
}

bool IsPointerEvent(std::uint32_t type) {
  return type == SDL_EVENT_MOUSE_MOTION || type == SDL_EVENT_MOUSE_BUTTON_DOWN || type == SDL_EVENT_MOUSE_BUTTON_UP ||
         type == SDL_EVENT_MOUSE_WHEEL;
}

bool Watch(void* context, SDL_Event* event) {
  static_cast<RelativeModeTracker*>(context)->Observe(*event);
  return true;
}

bool Fill(SDL_Window* window, WindowChange change, PlatformEvent* out) {
  WindowResizedEvent resized;
  resized.change = change;
  if (!SDL_GetWindowSize(window, &resized.logical_width, &resized.logical_height) ||
      !SDL_GetWindowSizeInPixels(window, &resized.pixel_width, &resized.pixel_height)) {
    return false;
  }
  const float scale = SDL_GetWindowDisplayScale(window);
  resized.display_scale = scale > 0.0F ? scale : 1.0F;
  out->payload = resized;
  return true;
}

GamepadConnectionEvent Connection(const SDL_GamepadDeviceEvent& device, bool connected, bool remapped) {
  GamepadConnectionEvent connection;
  connection.instance_id = device.which;
  connection.connected = connected;
  connection.remapped = remapped;
  return connection;
}

}

RelativeModeTracker::RelativeModeTracker(ModeQuery query) : query_(query != nullptr ? query : &SdlRelativeMode) {
  watching_ = SDL_AddEventWatch(&Watch, this);
}

RelativeModeTracker::~RelativeModeTracker() {
  if (watching_) SDL_RemoveEventWatch(&Watch, this);
}

void RelativeModeTracker::Observe(const SDL_Event& event) {
  if (!IsPointerEvent(event.type)) return;
  const std::uint32_t window_id = event.motion.windowID;
  const bool relative = query_(window_id);
  const std::lock_guard lock(mutex_);
  marks_[next_] = Mark{event.common.timestamp, event.type, window_id, relative, true};
  next_ = (next_ + 1) % kMarks;
}

bool RelativeModeTracker::RelativeFor(const SDL_Event& event) const {
  if (!IsPointerEvent(event.type)) return false;
  const std::uint32_t window_id = event.motion.windowID;
  {
    const std::lock_guard lock(mutex_);
    for (std::size_t step = 1; step <= kMarks; ++step) {
      const Mark& mark = marks_[(next_ + kMarks - step) % kMarks];
      if (!mark.used) break;
      if (mark.timestamp_ns == event.common.timestamp && mark.type == event.type && mark.window_id == window_id) {
        return mark.relative;
      }
    }
  }
  return query_(window_id);
}

bool ConvertSdlEvent(SDL_Window* window, const SDL_Event& source, bool relative, PlatformEvent* out) {
  if (out == nullptr) return false;
  out->timestamp_ns = source.common.timestamp;
  out->window_id = window != nullptr ? SDL_GetWindowID(window) : 0;
  const auto needs_window = [&] { return window != nullptr; };
  switch (source.type) {
    case SDL_EVENT_QUIT:
      out->window_id = 0;
      out->payload = QuitEvent{};
      return true;
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
      if (!needs_window()) return false;
      out->payload = QuitEvent{};
      return true;
    case SDL_EVENT_WINDOW_MOVED:
      if (!needs_window()) return false;
      out->payload = WindowMovedEvent{source.window.data1, source.window.data2};
      return true;
    case SDL_EVENT_WINDOW_MINIMIZED:
    case SDL_EVENT_WINDOW_RESTORED:
      if (!needs_window()) return false;
      out->payload = WindowMinimizedEvent{source.type == SDL_EVENT_WINDOW_MINIMIZED};
      return true;
    case SDL_EVENT_WINDOW_RESIZED: return needs_window() && Fill(window, WindowChange::kResized, out);
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: return needs_window() && Fill(window, WindowChange::kPixelSizeChanged, out);
    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
      return needs_window() && Fill(window, WindowChange::kDisplayScaleChanged, out);
    case SDL_EVENT_WINDOW_ENTER_FULLSCREEN: return needs_window() && Fill(window, WindowChange::kEnterFullscreen, out);
    case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN: return needs_window() && Fill(window, WindowChange::kLeaveFullscreen, out);
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
    case SDL_EVENT_WINDOW_FOCUS_LOST:
      if (!needs_window()) return false;
      out->payload = WindowFocusEvent{source.type == SDL_EVENT_WINDOW_FOCUS_GAINED};
      return true;
    case SDL_EVENT_WINDOW_MOUSE_ENTER:
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
      if (!needs_window()) return false;
      out->payload = PointerCrossingEvent{source.type == SDL_EVENT_WINDOW_MOUSE_ENTER};
      return true;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
      out->payload = KeyEvent{source.key.down, source.key.repeat, static_cast<std::uint32_t>(source.key.scancode),
                              static_cast<std::uint32_t>(source.key.key), static_cast<std::uint32_t>(source.key.mod)};
      return true;
    case SDL_EVENT_TEXT_INPUT:
      out->payload = TextInputEvent{source.text.text != nullptr ? source.text.text : ""};
      return true;
    case SDL_EVENT_TEXT_EDITING:
      out->payload = TextEditingEvent{source.edit.text != nullptr ? source.edit.text : "", source.edit.start,
                                      source.edit.length};
      return true;
    case SDL_EVENT_MOUSE_MOTION:
      out->payload = MouseMotionEvent{source.motion.x,    source.motion.y,     source.motion.xrel,
                                      source.motion.yrel, source.motion.state, relative};
      return true;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
      out->payload = MouseButtonEvent{source.button.down, source.button.button, source.button.clicks,
                                      source.button.x,    source.button.y,      relative};
      return true;
    case SDL_EVENT_MOUSE_WHEEL:
      out->payload = MouseWheelEvent{source.wheel.x, source.wheel.y, source.wheel.mouse_x, source.wheel.mouse_y, relative};
      return true;
    case SDL_EVENT_GAMEPAD_ADDED: out->payload = Connection(source.gdevice, true, false); return true;
    case SDL_EVENT_GAMEPAD_REMOVED: out->payload = Connection(source.gdevice, false, false); return true;
    case SDL_EVENT_GAMEPAD_REMAPPED: out->payload = Connection(source.gdevice, true, true); return true;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
      out->payload = GamepadAxisEvent{source.gaxis.which, source.gaxis.axis, source.gaxis.value};
      return true;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
      out->payload = GamepadButtonEvent{source.gbutton.which, source.gbutton.button, source.gbutton.down};
      return true;
    case SDL_EVENT_AUDIO_DEVICE_ADDED:
    case SDL_EVENT_AUDIO_DEVICE_REMOVED:
    case SDL_EVENT_AUDIO_DEVICE_FORMAT_CHANGED: out->payload = AudioDevicesChangedEvent{}; return true;
    default: return false;
  }
}

}
