// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

namespace nightcap::run {

// Unknown counts as yes; only a definite no turns the VRR limit off.
bool any_screen_can_do_vrr();
// Starts SDL; 0 when the rate is unknown.
double primary_screen_hz();

}
