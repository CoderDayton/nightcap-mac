// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>

namespace nightcap::overlay {

// True while it still moves.
inline bool Toward(float& value, float target, float step) {
    value = value < target ? std::min(target, value + step) : std::max(target, value - step);
    return value != target;
}

inline float Eased(float t) { return t * t * (3.0F - 2.0F * t); }

}
