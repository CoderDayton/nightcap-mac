// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <chrono>

#include "nightcap/platform/input/gamepad.h"

namespace nightcap::darwin::gc {

// Queues one gamepad event; flush applies the queue on the main thread.
void push(const platform::GamepadEvent& event);
void flush();

double stick_deadzone();

using RumbleSink = bool (*)(std::int64_t instance_id, const platform::GamepadRumble& motors, std::string* error);
void set_rumble_sink(RumbleSink sink);
void refresh_rumble(std::chrono::steady_clock::time_point now);

}
