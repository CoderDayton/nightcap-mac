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
// How a launcher tells the game ended: the lock free for 2 s, longer than a restart leaves it free.
inline constexpr std::chrono::milliseconds kGameEndPoll{500};
inline constexpr int kGameEndQuietPolls = 4;

// Returns once the game's lock has been free for `quiet_polls` looks in a row, so a restart's gap doesn't count.
void wait_for_game_end(const InstanceDir& dir, std::chrono::milliseconds poll, int quiet_polls);

}
