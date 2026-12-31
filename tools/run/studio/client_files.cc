// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "studio/client_files.h"

#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string_view>
#include <vector>

#include "launch/relaunch.h"
#include "launch/screen.h"
#include "launch_flags.h"
#include "nightcap/config/client_settings.h"
#include "nightcap/config/load.h"
#include "nightcap/darwin/appkit.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/desktop/app_menu.h"
#include "nightcap/desktop/dialog.h"
#include "nightcap/perf/frame_rate.h"
#include "nightcap/perf/saved_graphics.h"
#include "nightcap/runtime/text_file.h"
#include "studio_mcp.h"

namespace nightcap::run {
namespace {

std::filesystem::path studio_mcp_launcher(const nightcap::runtime::Paths& paths) {
    return paths.data_root() / "studio" / "StudioMCP";
}

}

void write_studio_mcp_launcher(const nightcap::runtime::Environment& environment,
                               const nightcap::runtime::Paths& paths) {
    std::vector<std::string> command{self_program()};
    if (const auto flatpak = environment.Get("FLATPAK_ID"); flatpak && !flatpak->empty()) {
        command = {"flatpak", "run", *flatpak};
    } else if (const auto appimage = nightcap::desktop::running_appimage(environment); !appimage.empty()) {
        command = {appimage.string()};
    }
    if (const auto written = nightcap::run::WriteStudioMcpLauncher(studio_mcp_launcher(paths), command); !written) {
        std::fprintf(stderr, "nightcap: Studio's MCP launcher: %s\n", written.error().message.c_str());
    }
}

void show_studio_failure(const nightcap::runtime::Environment& environment, bool headless, const std::string& message) {
    if (!headless) (void)nightcap::desktop::ShowFailureDialog(environment, "Studio could not start.\n\n" + message);
}

void use_studio_mcp_launcher(const runtime::Paths& paths) {
    const std::filesystem::path file = studio_mcp_launcher(paths);
    if (const auto launcher = StudioMcpLauncherPath(file)) {
        darwin::set_helper_launcher(*launcher);
        darwin::overlay_file(*launcher, file);
    }
}

void choose_studio_title_bar(const config::StudioSettings* settings) {
    constexpr const char* kMacTitleBar = "NIGHTCAP_STUDIO_MAC_TITLE_BAR";
    constexpr const char* kTitleButtons = "NIGHTCAP_STUDIO_TITLE_BUTTONS";
    if (settings != nullptr) {
        ::setenv(kMacTitleBar, settings->mac_title_bar ? "1" : "0", 1);
        ::setenv(kTitleButtons, settings->title_buttons == config::TitleButtons::kRight ? "right" : "left", 1);
    }
    const auto is = [](const char* name, std::string_view value) {
        const char* const held = std::getenv(name);
        return held != nullptr && held == value;
    };
    if (is(kMacTitleBar, "1")) darwin::appkit::use_mac_title_bar(is(kTitleButtons, "right"));
}

bool prepare_studio_flags(const runtime::Environment& environment, const runtime::Paths& paths,
                          const config::StudioSettings* settings, const std::filesystem::path& bundle, bool headless) {
    const std::filesystem::path studio_flags = paths.state_root() / "studio" / "ClientAppSettings.json";
    const std::filesystem::path studio_flags_seen = bundle / "Contents/MacOS/ClientSettings/ClientAppSettings.json";
    // Studio opens another place in a copy of itself, which takes the flags its first process wrote.
    if (settings == nullptr) nightcap::darwin::overlay_file(studio_flags_seen, studio_flags);
    if (settings != nullptr) {
        const nightcap::runtime::TextRead saved_settings =
            nightcap::runtime::ReadTextFile(std::filesystem::path(nightcap::darwin::home_directory()) /
                                                "Library/Roblox/GlobalBasicSettings_13_Studio.xml",
                                            true, 1 << 20);
        std::optional<long long> saved_cap;
        if (saved_settings) saved_cap = nightcap::perf::ParseSavedGraphics(saved_settings.text).frame_rate_cap;
        const double hz = headless ? 0 : primary_screen_hz();
        const std::optional<int> chosen =
            nightcap::perf::saved_settings_cap(nightcap::config::ToFrameRate(settings->frame_rate_limit), hz);
        const std::filesystem::path own_file = paths.config_root() / "studio" / "fflags.json";
        const nightcap::config::ClientSettingsJson own = nightcap::config::BuildClientSettings(own_file);
        if (!own) {
            std::fprintf(stderr, "nightcap: %s\n", own.error.c_str());
            (void)nightcap::desktop::ShowFailureDialog(environment,
                                                       "Nightcap could not apply your FFlags.\n\n" + own.error);
            return false;
        }
        if (own.from_file > 0) std::fprintf(stderr, "[nightcap] %zu FFlags from %s\n", own.from_file, own_file.c_str());
        const std::string flags =
            nightcap::run::StudioLaunchFlags(hz, saved_cap, chosen, settings->mac_title_bar, own.json);
        std::string error;
        if (nightcap::config::WriteClientSettingsFile(studio_flags, flags, &error)) {
            nightcap::darwin::overlay_file(studio_flags_seen, studio_flags);
        } else {
            std::fprintf(stderr, "nightcap: Studio FFlags: %s\n", error.c_str());
        }
    }
    return true;
}

}
