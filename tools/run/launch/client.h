// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <optional>

#include "launch/running.h"
#include "launch/start.h"
#include "nightcap/loader/linker.h"

namespace nightcap::run {

struct Client {
    // Never destroyed: exit handlers and threads of the client still run its code after main returns.
    loader::Linker& linker;
    std::filesystem::path bundle;
};

// Settles which executable to load. False when it isn't installed.
bool find_client(Start& start, Running& running);
// Brings up the Mac libraries and loads the client into them, without running any of it. Unset when it can't load.
std::optional<Client> load_client(Start& start, const Running& running);
// Runs the client to its end and returns its exit status.
int run_client(const Start& start, const Client& client);

}
