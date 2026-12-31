// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/config/theme_sync.h"

#include <cstdio>
#include <optional>
#include <string>

#include "nightcap/config/config_file.h"
#include "nightcap/runtime/roblox_theme.h"

namespace nightcap::config {
namespace {

using runtime::GameTheme;

std::optional<GameTheme> theme_setting(Theme theme) {
    switch (theme) {
    case Theme::kLight: return GameTheme::kLight;
    case Theme::kDark: return GameTheme::kDark;
    case Theme::kSystem: return GameTheme::kSystem;
    case Theme::kRoblox: break;
    }
    return std::nullopt;
}

}

bool SyncTheme(const ThemeFiles& files, Theme setting, bool desktop_dark) {
    const std::optional<runtime::ThemeSyncPlan> plan = runtime::PlanThemeSync(
        theme_setting(setting), runtime::ReadGameTheme(files.app_storage), runtime::ReadSyncedTheme(files.synced));
    const GameTheme theme = plan ? plan->theme : GameTheme::kSystem;
    const std::string name(runtime::GameThemeName(theme));
    bool saved = plan.has_value();
    if (plan && plan->write_game) {
        const Result<void> written = runtime::WriteGameTheme(files.app_storage, theme, desktop_dark);
        if (!written) std::fprintf(stderr, "[nightcap] theme: %s\n", written.error().message.c_str());
        saved = saved && written.has_value();
    }
    if (plan && plan->write_setting) saved = SaveSetting(files.config, "appearance.theme", name) && saved;
    if (saved) (void)runtime::WriteSyncedTheme(files.synced, theme);
    const bool dark = theme == GameTheme::kDark || (theme == GameTheme::kSystem && desktop_dark);
    std::fprintf(stderr, "[nightcap] theme: %s, %s\n", name.c_str(), dark ? "dark" : "light");
    return dark;
}

}
