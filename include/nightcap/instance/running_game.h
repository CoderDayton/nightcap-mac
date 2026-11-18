// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <chrono>
#include <optional>

#include "nightcap/base/result.h"
#include "nightcap/instance/channel.h"
#include "nightcap/instance/instance_dir.h"

namespace nightcap::instance {

enum class GameState { kNotRunning, kRunning, kUnreachable };

struct GameProbe {
  GameState state = GameState::kNotRunning;
  std::optional<RunningDescription> description;
};

GameProbe probe_game(const InstanceDir& dir);
Result<void> stop_game(const InstanceDir& dir, std::chrono::milliseconds timeout);
Result<void> restart_game(const InstanceDir& dir, std::chrono::milliseconds timeout);

}
