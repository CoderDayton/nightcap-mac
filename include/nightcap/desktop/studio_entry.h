// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/desktop/app_menu.h"

namespace nightcap::desktop {

struct StudioEntryPlaces {
    // The user's own copy of Studio's entry, which wins over a package's.
    std::filesystem::path entry;
    std::vector<std::filesystem::path> package_entries;
    // The user's own Nightcap entry, whose way of starting Nightcap Studio's entry keeps.
    std::filesystem::path player_entry;
    std::filesystem::path program;
    std::filesystem::path types;
    std::filesystem::path types_source;
};

StudioEntryPlaces studio_entry_places(const AppMenuPlaces& menu, const std::filesystem::path& program, bool appimage);

bool studio_entry_shown(const StudioEntryPlaces& places);
// Off keeps the file with Hidden=true, so neither a package nor an AppImage start brings the entry back.
Result<void> show_studio_entry(const StudioEntryPlaces& places, bool shown);

}
