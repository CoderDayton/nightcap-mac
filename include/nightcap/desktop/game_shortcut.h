// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/desktop/app_menu.h"

namespace nightcap::desktop {

struct GameShortcutPlaces {
    std::filesystem::path applications;
    std::filesystem::path desktop;
    // Copies of the games' icons: the launcher's own cache drops a game that leaves the server list.
    std::filesystem::path icons;
    // Nightcap's entries, the user's own first; a shortcut starts Nightcap the way the first one found does.
    std::vector<std::filesystem::path> nightcap_entries;
    std::filesystem::path program;
};

GameShortcutPlaces game_shortcut_places(const AppMenuPlaces& menu, const std::filesystem::path& desktop,
                                        const std::filesystem::path& data_root, const std::filesystem::path& program,
                                        const std::filesystem::path& appimage);

struct ShortcutGame {
    std::int64_t place_id = 0;
    // From Roblox, so anyone can have written it.
    std::string name;
    std::filesystem::path icon;
};

std::filesystem::path game_shortcut_file(const std::filesystem::path& folder, std::int64_t place_id);
Result<void> add_game_shortcut(const GameShortcutPlaces& places, const std::filesystem::path& folder,
                               const ShortcutGame& game);
Result<void> remove_game_shortcut(const GameShortcutPlaces& places, const std::filesystem::path& folder,
                                  std::int64_t place_id);

// Points shortcuts at Nightcap again after its start command changed, as when an AppImage moves.
Result<void> refresh_game_shortcuts(const GameShortcutPlaces& places);

}
