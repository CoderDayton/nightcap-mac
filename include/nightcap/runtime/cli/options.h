// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <string>

namespace nightcap::runtime {

// kStudioMcp hands every argument after --studio-mcp to Studio's MCP program.
enum class CommandMode { kRun, kHelp, kVersion, kLauncher, kDesktopSetup, kStudioMcp };
enum class LauncherPage { kHome, kSettings };
enum class WindowMode { kUnspecified, kHeadless, kWindowed };
enum class VrChoice { kUnspecified, kOn, kOff };

struct CommandLineOptions {
    CommandMode mode = CommandMode::kRun;
    LauncherPage launcher_page = LauncherPage::kHome;
    // --play: start the game even where a plain `nightcap` would open the launcher.
    bool play = false;
    // --studio: start the installed Roblox Studio.
    bool studio = false;
    // The absolute path of the place file Studio opens.
    std::string place;
    // The published place Studio opens, and its experience.
    std::int64_t place_id = 0;
    std::int64_t universe_id = 0;
    WindowMode window_mode = WindowMode::kUnspecified;
    VrChoice vr = VrChoice::kUnspecified;
    std::string graphics_backend;
    std::string system_root;
    std::string profile_path;
    bool continue_unbound = false;
    bool child = false;
    bool add_to_app_menu = false;
    bool open_roblox_links = false;
    std::string link;
    int link_index = -1;
    int executable_index = -1;
};

struct CommandLineParseResult {
    CommandLineOptions options;
    std::string error;

    explicit operator bool() const { return error.empty(); }
};

std::string CommandLineUsage();
CommandLineParseResult ParseCommandLine(int argc, const char* const argv[]);
bool ApplyCommandLineEnvironment(const CommandLineOptions& options, std::string* error);
// True for a plain `nightcap` from the app menu: no client chosen, no link and no game option. The
// caller still checks launcher.open_game_directly.
bool StartsInLauncher(const CommandLineOptions& options);
void ScrubCommandLineLaunchArguments(const CommandLineOptions& options, int argc, char* argv[]);

}
