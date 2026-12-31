// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <optional>
#include <string>

#include "nightcap/loader/linker.h"
#include "nightcap/runtime/cli/options.h"
#include "nightcap/runtime/env.h"
#include "nightcap/runtime/paths.h"

namespace nightcap::run {

struct Start {
    const runtime::ProcessEnvironment& environment;
    const runtime::Paths& paths;
    const runtime::CommandLineOptions& command;
    int argc;
    char** argv;

    // Roblox Studio gets Nightcap's process setup but none of what exists for playing.
    bool studio = false;
    // The updater's client, not one named on the command line.
    bool installed = false;
    bool update_here = false;
    bool headless = false;
    // Where the client's own arguments begin in argv.
    int first = 0;
    std::string link{};
    std::filesystem::path executable{};
    loader::LoadOptions options{};
};

// Fills in the rest of `start`. An exit status when this process has nothing more to start.
std::optional<int> settle_start(Start& start);

}
