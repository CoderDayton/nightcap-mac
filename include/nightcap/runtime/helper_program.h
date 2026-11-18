// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <string_view>

#include "nightcap/base/result.h"
#include "nightcap/runtime/environment.h"

namespace nightcap::runtime {

std::filesystem::path FindHelperProgram(const Environment& environment, std::string_view override_variable,
                                        std::string_view name);
std::filesystem::path InstalledSystemRoot();
Result<void> ExecSettingsWindow(const Environment& environment);

}
