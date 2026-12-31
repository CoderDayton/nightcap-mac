// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>

#include "launch/running.h"
#include "launch/start.h"
#include "nightcap/config/settings.h"

namespace nightcap::run {

// Studio's own keychain, displays, cursors and window identity, before anything of it loads.
void use_studio_identity();

// Null in a copy of Studio, which opens another place and reads no settings.
const config::StudioSettings* studio_settings(const Running& running);

// Studio's sign-in, dialogs and FFlags, once it's loaded. False when the launch must stop.
bool set_up_studio(const Start& start, const Running& running, const std::filesystem::path& bundle);

}
