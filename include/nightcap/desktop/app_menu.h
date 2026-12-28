// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/runtime/env.h"
#include "nightcap/runtime/paths.h"

namespace nightcap::desktop {

// Packages install their own entry; an AppImage has none until it adds this.
inline constexpr char kAppMenuEntryName[] = "io.github.CoderDayton.nightcap-mac.appimage.desktop";
inline constexpr char kStudioMenuEntryName[] = "io.github.CoderDayton.nightcap-mac-studio.appimage.desktop";

struct AppMenuPlaces {
    std::filesystem::path entry;
    // Named like the packages' icon, so the App icon choice in Settings applies.
    std::filesystem::path icon;
    std::filesystem::path icon_choice;
    std::filesystem::path asked;
    // Studio's entry, added and removed with the Player's; none while `studio_entry` is empty.
    std::filesystem::path studio_entry;
    std::filesystem::path studio_icon;
    std::filesystem::path studio_icon_choice;
    // Tells the desktop which files are Roblox places.
    std::filesystem::path studio_types;
    std::vector<std::filesystem::path> package_entries;
    // Where desktops look up the default app for a link, in the spec's order.
    std::vector<std::filesystem::path> link_defaults;
    std::filesystem::path user_link_defaults;
    // Where desktop entries live, the user's first.
    std::vector<std::filesystem::path> application_dirs;
};

AppMenuPlaces app_menu_places(const runtime::Environment& environment, const runtime::Paths& paths);

std::filesystem::path running_appimage(const runtime::Environment& environment);

std::filesystem::path appimage_icon(const runtime::Environment& environment);

// `program` quoted for an entry's Exec key.
Result<std::string> exec_argument(const std::filesystem::path& program);

// Fails for a path a desktop entry can't hold (a line break or other control
// character). `studio` writes the entry that starts Roblox Studio.
Result<std::string> app_menu_entry(const std::filesystem::path& appimage, bool studio = false);

bool should_ask_for_app_menu(const AppMenuPlaces& places, const std::filesystem::path& appimage, bool wanted);
Result<void> note_app_menu_asked(const AppMenuPlaces& places);

enum class AppMenuChange { kNone, kAdded, kUpdated, kRemoved };

struct AppMenuUpdate {
    AppMenuChange change = AppMenuChange::kNone;
    // Roblox links had no default app, so they now open the entry.
    bool took_links = false;
    // Problems that left the entry usable, such as an unreadable icon.
    std::vector<std::string> warnings;
};

// Studio's icon and file type are read from the folder of `icon_source`.
Result<AppMenuUpdate> update_app_menu(const AppMenuPlaces& places, const std::filesystem::path& appimage,
                                      const std::filesystem::path& icon_source, bool wanted);

// `nightcap --add-to-app-menu --open-roblox-links`, for install scripts.
struct DesktopSetup {
    bool app_menu = false;
    bool roblox_links = false;
};

struct DesktopSetupResult {
    AppMenuChange change = AppMenuChange::kNone;
    std::vector<std::string> warnings;
};

// An AppImage needs its own entry for either, so `save_app_menu_setting` turns on runtime.app_menu_entry
// first; without it the next start would remove the entry. A package's entry is used as it is.
Result<DesktopSetupResult> set_up_desktop(const AppMenuPlaces& places, const std::filesystem::path& appimage,
                                          const std::filesystem::path& icon_source, DesktopSetup what,
                                          const std::function<bool()>& save_app_menu_setting);

}
