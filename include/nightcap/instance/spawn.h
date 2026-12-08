// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "nightcap/base/result.h"

namespace nightcap::instance {

struct LaunchCommand {
    std::filesystem::path program;
    std::vector<std::string> arguments;
    std::vector<std::string> environment;
    std::filesystem::path working_directory;
};

LaunchCommand this_launch(int argc, char** argv);
Result<void> spawn_detached(const LaunchCommand& command);
Result<void> spawn_after_exit(const LaunchCommand& command);
Result<void> replace_process(const LaunchCommand& command);

}
