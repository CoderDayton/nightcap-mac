// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <chrono>
#include <filesystem>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/base/result.h"

namespace nightcap::settings {

struct UpdaterRun {
  int status = 0;
  std::string out;
  std::string err;
};

// Runs `nightcap-updater args...` with no input and keeps the first 16 KiB of each output; SIGTERM on stop or timeout.
Result<UpdaterRun> RunUpdater(const std::filesystem::path& program, const std::vector<std::string>& args,
                              std::stop_token stop, std::chrono::milliseconds timeout);

std::string LastLine(std::string_view text);

}
