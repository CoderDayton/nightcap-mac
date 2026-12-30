// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <charconv>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <optional>
#include <string_view>
#include <system_error>
#include <utility>

#include "nightcap/instance/launch_link.h"
#include "nightcap/runtime/cli/options.h"

namespace nightcap::runtime {
namespace {

std::optional<std::string> TakeValue(int argc, const char* const argv[], int& index) {
    const char* next = index + 1 < argc ? argv[index + 1] : nullptr;
    if (next == nullptr || *next == '\0' || std::string_view(next).starts_with("--")) return std::nullopt;
    ++index;
    return std::string(next);
}

std::string LinkProblem(const CommandLineOptions& options, const char* link) {
    if (!options.link.empty()) return "only one Roblox link can be opened at a time";
    if (!instance::is_roblox_launch_link(link) && !instance::is_studio_sign_in_link(link))
        return "not a roblox-player:, roblox:, roblox-studio: or roblox-studio-auth: link";
    return {};
}

}

CommandLineParseResult ParseCommandLine(int argc, const char* const argv[]) {
    CommandLineParseResult result;
    CommandLineOptions& options = result.options;

    const auto fail = [&result](std::string message) {
        result.error = std::move(message);
        return result;
    };
    const auto take_link = [&](const char* link, int index) {
        if (instance::is_studio_edit_link(link)) {
            const std::optional<instance::StudioPlace> place = instance::studio_edit_place(link);
            if (!place || !options.link.empty() || options.place_id > 0 || options.universe_id > 0) {
                result.error = place ? "only one Roblox link or place can be opened at a time"
                                     : "this roblox-studio: link doesn't name a place to edit";
                return false;
            }
            options.studio = true;
            options.place_id = place->place_id;
            options.universe_id = place->universe_id;
            options.link_index = index;
            return true;
        }
        result.error = LinkProblem(options, link);
        if (!result.error.empty()) return false;
        options.link = link;
        options.link_index = index;
        options.studio = options.studio || instance::is_studio_sign_in_link(link);
        return true;
    };

    if (argc > 1 && argv != nullptr && argv[1] != nullptr && std::string_view(argv[1]) == "--studio-mcp") {
        options.mode = CommandMode::kStudioMcp;
        options.studio = true;
        return result;
    }

    int index = 1;
    for (; index < argc; ++index) {
        if (argv == nullptr || argv[index] == nullptr) return fail("invalid null command-line argument");
        const std::string_view argument = argv[index];
        if (!argument.starts_with("--") && argument != "-h") break;

        const auto take_value = [&](std::string& target) {
            std::optional<std::string> value = TakeValue(argc, argv, index);
            if (!value) {
                result.error = "missing value for " + std::string(argument);
                return false;
            }
            target = std::move(*value);
            return true;
        };

        if (argument == "--help" || argument == "-h") {
            options.mode = CommandMode::kHelp;
            return result;
        }
        if (argument == "--version") {
            options.mode = CommandMode::kVersion;
            return result;
        }
        if (argument == "--launcher" || argument == "--settings") {
            options.mode = CommandMode::kLauncher;
            options.launcher_page = argument == "--launcher" ? LauncherPage::kHome : LauncherPage::kSettings;
        } else if (argument == "--add-to-app-menu" || argument == "--open-roblox-links") {
            options.mode = CommandMode::kDesktopSetup;
            (argument == "--add-to-app-menu" ? options.add_to_app_menu : options.open_roblox_links) = true;
        } else if (argument == "--play") {
            options.play = true;
        } else if (argument == "--studio") {
            options.studio = true;
        } else if (argument == "--place-id" || argument == "--universe-id") {
            std::string text;
            if (!take_value(text)) return result;
            std::int64_t& id = argument == "--place-id" ? options.place_id : options.universe_id;
            const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), id);
            if (error != std::errc{} || end != text.data() + text.size() || id <= 0)
                return fail(std::string(argument) + " takes a number");
        } else if (argument == "--headless" || argument == "--windowed") {
            const WindowMode asked = argument == "--headless" ? WindowMode::kHeadless : WindowMode::kWindowed;
            if (options.window_mode != WindowMode::kUnspecified && options.window_mode != asked) {
                return fail("--headless and --windowed cannot be combined");
            }
            options.window_mode = asked;
        } else if (argument == "--vr" || argument == "--no-vr") {
            const VrChoice asked = argument == "--vr" ? VrChoice::kOn : VrChoice::kOff;
            if (options.vr != VrChoice::kUnspecified && options.vr != asked)
                return fail("--vr and --no-vr cannot be combined");
            options.vr = asked;
        } else if (argument == "--graphics") {
            if (!take_value(options.graphics_backend)) return result;
            if (options.graphics_backend != "metal" && options.graphics_backend != "opengl") {
                return fail("--graphics takes metal or opengl");
            }
        } else if (argument == "--continue") {
            options.continue_unbound = true;
        } else if (argument == "--child") {
            options.child = true;
        } else if (argument == "--profile") {
            if (!take_value(options.profile_path)) return result;
        } else if (argument == "--system-root") {
            if (!take_value(options.system_root)) return result;
        } else if (argument == "--launch-uri") {
            std::string link;
            if (!take_value(link) || !take_link(link.c_str(), index)) return result;
        } else {
            return fail("unknown option: " + std::string(argument));
        }
    }

    if (index < argc && (instance::is_roblox_launch_link(argv[index]) ||
                         instance::is_studio_sign_in_link(argv[index]) || instance::is_studio_edit_link(argv[index]))) {
        if (!take_link(argv[index], index)) return result;
        ++index;
    }
    if (options.studio && index + 1 == argc) {
        std::error_code error;
        const std::filesystem::path place = std::filesystem::absolute(argv[index], error);
        if (!error && instance::is_roblox_place_path(place.native())) {
            options.place = place.string();
            ++index;
        }
    }
    if (index < argc) {
        if (!options.link.empty()) return fail("a Roblox link opens in the installed client, not with an executable");
        options.executable_index = index;
    }

    if (options.studio) {
        if (options.play) return fail("--play and --studio cannot be combined");
        if (!options.link.empty() && !instance::is_studio_sign_in_link(options.link))
            return fail("a Roblox link opens in Roblox, not with --studio");
        if (!options.link.empty() && (!options.place.empty() || options.place_id > 0))
            return fail("a Studio sign-in link opens on its own");
        if (options.executable_index >= 0) return fail("--studio takes one .rbxl or .rbxlx file, or nothing");
    }
    if (options.place_id > 0 || options.universe_id > 0) {
        if (!options.studio || options.place_id == 0 || options.universe_id == 0)
            return fail("--place-id and --universe-id go together, with --studio");
        if (!options.place.empty()) return fail("--studio opens a file or a published place, not both");
    }
    if (options.mode == CommandMode::kLauncher && argc != 2) {
        return fail(options.launcher_page == LauncherPage::kHome ? "--launcher must be used on its own"
                                                                 : "--settings must be used on its own");
    }
    if (options.mode == CommandMode::kDesktopSetup &&
        argc != 1 + int{options.add_to_app_menu} + int{options.open_roblox_links}) {
        return fail("--add-to-app-menu and --open-roblox-links take no other options");
    }
    if (options.child && (options.executable_index < 0 || !options.link.empty())) {
        return fail("--child needs an executable");
    }
    return result;
}

void ScrubCommandLineLaunchArguments(const CommandLineOptions& options, int argc, char* argv[]) {
    if (argv == nullptr || options.link_index <= 0 || options.link_index >= argc) return;
    char* link = argv[options.link_index];
    if (link == nullptr) return;
    volatile char* wiped = link;
    for (std::size_t left = std::strlen(link); left > 0; --left) *wiped++ = '\0';
}

bool StartsInLauncher(const CommandLineOptions& options) {
    return options.mode == CommandMode::kRun && !options.play && !options.studio && options.executable_index < 0 &&
           options.link.empty() && options.window_mode == WindowMode::kUnspecified &&
           options.vr == VrChoice::kUnspecified && options.graphics_backend.empty() && options.system_root.empty() &&
           options.profile_path.empty() && !options.continue_unbound && !options.child;
}

}
