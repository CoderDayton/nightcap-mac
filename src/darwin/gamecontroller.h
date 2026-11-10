// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "nightcap/platform/gamepad.h"

namespace nightcap::darwin::gc {

// Queues one gamepad event; flush applies the queue on the main thread.
void push(const platform::GamepadEvent& event);
void flush();

}
