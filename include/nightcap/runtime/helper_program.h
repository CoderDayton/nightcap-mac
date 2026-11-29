// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <string_view>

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

}
