// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "nightcap/base/result.h"
#include "nightcap/runtime/env.h"
#include "nightcap/runtime/paths.h"

namespace nightcap::update {

class UpdaterOutput {
public:
    void feed(std::string_view bytes);
    void finish();
    const std::string& failure() const { return failure_; }

private:
    void complete_line();

    std::string line_;
    bool overflow_ = false;
    std::string failure_;
};

std::string_view utf8_prefix(std::string_view text, std::size_t max_bytes);
std::string exit_details(int wait_status, std::string_view reported);
std::string describe_update_failure(std::string_view details);
// Installs or updates Roblox in this process. Only for a start with no launcher to open.
Result<bool> run_startup_update(const runtime::Environment& environment, const runtime::Paths& paths);
std::filesystem::path active_client_executable(const runtime::Paths& paths);
// The installed Roblox Studio's executable; empty when Studio isn't installed.
std::filesystem::path active_studio_executable(const runtime::Paths& paths);
std::optional<std::filesystem::path> find_updater(const runtime::Environment& environment);

enum class StartupRoblox { kPlay, kUpdate };

// Asks `nightcap-updater assess` whether the installed Roblox can still join games; never downloads.
// kUpdate when it is missing or too old. Roblox's answer is awaited for `online_wait`, then the last
// one seen is used; with no answer at all, an installed Roblox plays.
StartupRoblox check_startup_roblox(const runtime::Environment& environment, const runtime::Paths& paths,
                                   std::chrono::milliseconds online_wait = std::chrono::seconds(3));

}
