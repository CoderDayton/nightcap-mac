// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>

#include "launch/running.h"
#include "launch/start.h"

namespace nightcap::run {

// The game's sign-in, files, 3D scene and live settings, once it's loaded. False when the launch must stop.
bool set_up_player(const Start& start, Running& running, const std::filesystem::path& bundle);

}
