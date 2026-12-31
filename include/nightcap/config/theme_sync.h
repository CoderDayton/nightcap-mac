// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>

#include "nightcap/config/settings.h"

namespace nightcap::config {

struct ThemeFiles {
    std::filesystem::path config;
    // The client's own settings, which hold the theme it shows.
    std::filesystem::path app_storage;
    // What both sides last agreed on, to tell which one changed since.
    std::filesystem::path synced;
};

// Before the client starts: makes appearance.theme and the client's theme agree. Returns whether the client starts dark.
bool SyncTheme(const ThemeFiles& files, Theme setting, bool desktop_dark);

}
