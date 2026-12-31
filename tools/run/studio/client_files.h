// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <string>

#include "nightcap/config/settings.h"
#include "nightcap/runtime/env.h"
#include "nightcap/runtime/paths.h"

namespace nightcap::run {

// Studio is opened from the app menu or a file manager, where nobody reads stderr.
void show_studio_failure(const runtime::Environment& environment, bool headless, const std::string& message);

void write_studio_mcp_launcher(const runtime::Environment& environment, const runtime::Paths& paths);
void use_studio_mcp_launcher(const runtime::Paths& paths);

// `settings` is null in a copy of Studio, which reads none and takes what its first process chose.
void choose_studio_title_bar(const config::StudioSettings* settings);
// Lays Studio's FFlags over the ones in `bundle`. False when the launch must stop.
bool prepare_studio_flags(const runtime::Environment& environment, const runtime::Paths& paths,
                          const config::StudioSettings* settings, const std::filesystem::path& bundle, bool headless);

}
