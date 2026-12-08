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

struct HelperRun {
    int status = 0;
    std::string out;
    std::string err;
};

// Runs `program args...` with no input and keeps the first 16 KiB of each output; SIGTERM on stop or timeout.
// `what` names it in errors, e.g. "the updater".
Result<HelperRun> RunHelper(const std::filesystem::path& program, const std::vector<std::string>& args,
                            std::stop_token stop, std::chrono::milliseconds timeout,
                            std::string_view what = "the updater");

std::string LastLine(std::string_view text);

}
