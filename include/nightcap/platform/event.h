// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <variant>

#include "nightcap/platform/input/gamepad.h"
#include "nightcap/platform/input/keyboard.h"
#include "nightcap/platform/input/mouse.h"
#include "nightcap/platform/window_events.h"

namespace nightcap::platform {

using PlatformEventPayload = std::variant<QuitEvent,
                                          WindowResizedEvent,
                                          WindowMovedEvent,
                                          WindowMinimizedEvent,
                                          WindowFocusEvent,
                                          KeyEvent,
                                          TextInputEvent,
                                          TextEditingEvent,
                                          MouseMotionEvent,
                                          MouseButtonEvent,
                                          MouseWheelEvent,
                                          GamepadConnectionEvent,
                                          GamepadAxisEvent,
                                          GamepadButtonEvent,
                                          AudioDevicesChangedEvent,
                                          PointerCrossingEvent>;

struct PlatformEvent {
  std::uint64_t timestamp_ns = 0;
  std::uint32_t window_id = 0;
  PlatformEventPayload payload = QuitEvent{};
};

}
