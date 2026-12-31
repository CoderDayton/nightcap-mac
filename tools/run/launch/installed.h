// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>

#include "nightcap/runtime/env.h"
#include "nightcap/runtime/paths.h"

// Only in a build with the updater.
namespace nightcap::run {

// The installed client's executable, after updating it here when `update` asks for that. Empty when the
// launch must stop.
std::filesystem::path installed_client(const runtime::Environment& environment, const runtime::Paths& paths,
                                       bool update);
// The launcher and nightcap-updater update Studio; a start never does.
std::filesystem::path installed_studio(const runtime::Paths& paths);
std::filesystem::path installed_system_root();

}
