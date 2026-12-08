// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_RUNTIME_ROBLOX_THEME_H_
#define NIGHTCAP_RUNTIME_ROBLOX_THEME_H_

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string_view>

#include "nightcap/base/result.h"

namespace nightcap::runtime {

enum class GameTheme : std::uint8_t { kLight, kDark, kSystem };

std::string_view GameThemeName(GameTheme theme);

std::optional<GameTheme> ReadGameTheme(const std::filesystem::path& app_storage);
Result<void> WriteGameTheme(const std::filesystem::path& app_storage, GameTheme theme, bool desktop_dark);

struct ThemeSyncPlan {
    GameTheme theme = GameTheme::kSystem;
    bool write_setting = false;
    bool write_game = false;
};

std::optional<ThemeSyncPlan> PlanThemeSync(std::optional<GameTheme> setting, std::optional<GameTheme> game,
                                           std::optional<GameTheme> last_synced);

std::optional<GameTheme> ReadSyncedTheme(const std::filesystem::path& file);
Result<void> WriteSyncedTheme(const std::filesystem::path& file, GameTheme theme);

}  // namespace nightcap::runtime

#endif  // NIGHTCAP_RUNTIME_ROBLOX_THEME_H_
