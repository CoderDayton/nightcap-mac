// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <optional>

#include "nightcap/config/settings.h"
#include "nightcap/network/http_client.h"
#include "nightcap/runtime/env.h"
#include "nightcap/runtime/paths.h"

namespace nightcap::run {

// The CA file Roblox reads in place of its own; Nightcap's lookups trust the same.
std::optional<std::filesystem::path> roblox_ca_bundle(const config::Settings& settings, const runtime::Paths& paths);
network::HttpOptions http_options(const config::Settings& settings, const runtime::Paths& paths);

// The CA files Roblox and Nightcap's lookups trust. Returns false when the launch must stop.
bool prepare_trust(const runtime::Environment& environment, const runtime::Paths& paths, config::Settings& settings);

}
