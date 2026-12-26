// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>

namespace nightcap::instance {

// Desktops learn of a new link handler or file type from caches beside `applications`, a folder of desktop
// entries. Starts the tools that rebuild them and returns at once.
void refresh_app_cache(const std::filesystem::path& applications);

}
