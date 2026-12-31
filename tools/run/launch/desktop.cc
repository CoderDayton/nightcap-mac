// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "launch/desktop.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "launch/session.h"
#include "nightcap/config/bootstrap.h"
#include "nightcap/config/config_file.h"
#include "nightcap/config/load.h"
#include "nightcap/desktop/app_menu.h"
#include "nightcap/desktop/dialog.h"
#include "nightcap/instance/app_cache.h"
#include "nightcap/instance/instance_dir.h"
#include "nightcap/runtime/helper_program.h"

namespace nightcap::run {

int open_launcher(const nightcap::runtime::Environment& environment, const nightcap::runtime::Paths& paths,
                  nightcap::runtime::LauncherPage page) {
    // The window finds and restarts a running Nightcap through these.
    const auto dir = instance_dir_for(paths);
    if (dir) {
        setenv(nightcap::instance::kInstanceDirVariable, dir->path().c_str(), 1);
    } else {
        std::fprintf(stderr, "[nightcap] the launcher cannot restart Nightcap: %s\n", dir.error().message.c_str());
    }
    const nightcap::Result<void> opened = nightcap::runtime::ExecLauncher(environment, page);
    const std::string error = opened ? std::string("the launcher did not start") : opened.error().message;
    std::fprintf(stderr, "nightcap: %s\n", error.c_str());
    // Started from the app menu there is no terminal to read that on.
    (void)nightcap::desktop::ShowFailureDialog(environment, error);
    return 1;
}

std::optional<nightcap::config::Settings> launcher_settings(const nightcap::runtime::Environment& environment,
                                                            const nightcap::runtime::Paths& paths) {
#ifndef NIGHTCAP_HAS_LAUNCHER
    // A build whose nightcap_launcher shows only dialogs has no launcher window to open.
    (void)environment;
    (void)paths;
    return std::nullopt;
#else
    if (nightcap::runtime::enabled(environment, "NIGHTCAP_ISOLATED_CANARY")) return std::nullopt;
    if (!nightcap::desktop::HasGraphicalSession(environment)) return std::nullopt;
    if (nightcap::runtime::FindHelperProgram(environment, "NIGHTCAP_LAUNCHER_HELPER", "nightcap_launcher").empty()) {
        return std::nullopt;
    }
    if (!nightcap::config::EnsureConfigFile(paths.config_file(), paths.config_file_0x())) return std::nullopt;
    const nightcap::config::LoadResult config = nightcap::config::Load(environment, paths.config_file());
    if (!config || config.settings.runtime.headless) return std::nullopt;
    return config.settings;
#endif
}

bool opens_launcher(const nightcap::runtime::CommandLineOptions& command,
                    const nightcap::runtime::Environment& environment, const nightcap::runtime::Paths& paths) {
    if (!nightcap::runtime::StartsInLauncher(command)) return false;
    const std::optional<nightcap::config::Settings> settings = launcher_settings(environment, paths);
    return settings && !settings->launcher.open_game_directly;
}

int set_up_desktop(const nightcap::runtime::Environment& environment, const nightcap::runtime::Paths& paths,
                   const nightcap::runtime::CommandLineOptions& command) {
    namespace desktop = nightcap::desktop;
    if (environment.HasNonEmpty("FLATPAK_ID")) {
        std::fputs(
            "nightcap: the Flatpak cannot change your desktop's defaults; pick Nightcap for Roblox links in its "
            "default apps settings\n",
            stderr);
        return 1;
    }
    const desktop::AppMenuPlaces places = desktop::app_menu_places(environment, paths);
    const std::filesystem::path appimage = desktop::running_appimage(environment);
    const auto done = desktop::set_up_desktop(
        places, appimage, desktop::appimage_icon(environment),
        {.app_menu = command.add_to_app_menu, .roblox_links = command.open_roblox_links},
        [&] { return nightcap::config::SaveSetting(paths.config_file(), "runtime.app_menu_entry", "true"); });
    if (!done) {
        std::fprintf(stderr, "nightcap: %s\n", done.error().message.c_str());
        return 1;
    }
    for (const std::string& warning : done->warnings) std::fprintf(stderr, "nightcap: %s\n", warning.c_str());
    if (done->change != desktop::AppMenuChange::kNone)
        nightcap::instance::refresh_app_cache(places.entry.parent_path());
    if (command.add_to_app_menu) std::puts("Nightcap is in the app menu");
    if (command.open_roblox_links) std::puts("Roblox links from the website open Nightcap");
    return 0;
}

void sync_app_menu(const nightcap::runtime::Environment& environment, const nightcap::runtime::Paths& paths,
                   nightcap::config::Settings& settings, bool headless) {
    namespace desktop = nightcap::desktop;
    const desktop::AppMenuPlaces places = desktop::app_menu_places(environment, paths);
    const std::filesystem::path appimage = desktop::running_appimage(environment);
    if (!headless && desktop::should_ask_for_app_menu(places, appimage, settings.runtime.app_menu_entry)) {
        const std::optional<desktop::DialogHelper> dialogs = desktop::DialogHelper::Find(environment);
        const std::optional<std::size_t> answer =
            dialogs ? dialogs->Ask("Add Nightcap to the app menu?",
                                   "It opens this AppImage and Roblox links from the website. You can change this "
                                   "in Settings > Launcher.",
                                   {"Not Now", "Add"})
                    : std::nullopt;
        // An "Add" that could not be saved asks again next time.
        if (answer && *answer == 1 &&
            nightcap::config::SaveSetting(paths.config_file(), "runtime.app_menu_entry", "true")) {
            settings.runtime.app_menu_entry = true;
        }
        if (answer && (*answer != 1 || settings.runtime.app_menu_entry)) {
            if (const auto noted = desktop::note_app_menu_asked(places); !noted) {
                std::fprintf(stderr, "[appimage] %s\n", noted.error().message.c_str());
            }
        }
    }
    const auto updated = desktop::update_app_menu(places, appimage, desktop::appimage_icon(environment),
                                                  settings.runtime.app_menu_entry);
    if (!updated) {
        std::fprintf(stderr, "[appimage] app menu entry: %s\n", updated.error().message.c_str());
        return;
    }
    for (const std::string& warning : updated->warnings) std::fprintf(stderr, "[appimage] %s\n", warning.c_str());
    if (updated->took_links) std::fputs("[appimage] Roblox links now open this AppImage\n", stderr);
    if (updated->change != desktop::AppMenuChange::kNone)
        nightcap::instance::refresh_app_cache(places.entry.parent_path());
    switch (updated->change) {
    case desktop::AppMenuChange::kAdded: std::fprintf(stderr, "[appimage] added to the app menu\n"); break;
    case desktop::AppMenuChange::kUpdated:
        std::fprintf(stderr, "[appimage] app menu entry now opens %s\n", appimage.c_str());
        break;
    case desktop::AppMenuChange::kRemoved: std::fprintf(stderr, "[appimage] removed the app menu entry\n"); break;
    case desktop::AppMenuChange::kNone: break;
    }
}

}
