// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/runtime/cli/options.h"
#include "nightcap/runtime/env.h"

namespace nightcap::runtime {

std::filesystem::path FindHelperProgram(const Environment& environment, std::string_view override_variable,
                                        std::string_view name);
// The `nightcap` program, for starting the game from a helper such as
// Settings. NIGHTCAP_GAME_PROGRAM overrides it.
std::filesystem::path FindGameProgram(const Environment& environment);
std::filesystem::path InstalledSystemRoot();
Result<void> ExecLauncher(const Environment& environment, LauncherPage page);

// A start that opened the launcher to update Roblox first: its `nightcap` arguments, for the launcher
// to run once the update is done. In the environment, not the command line, since a link holds a ticket.
inline constexpr char kPendingJoinVariable[] = "NIGHTCAP_PENDING_JOIN";
// Set on every start from the launcher, which owns Roblox updates: the game skips its own check.
inline constexpr char kFromLauncherVariable[] = "NIGHTCAP_FROM_LAUNCHER";
// Empty when there is nothing to carry or an argument can't be carried.
std::string EncodePendingJoin(const std::vector<std::string>& arguments);
std::vector<std::string> DecodePendingJoin(std::string_view text);

}
