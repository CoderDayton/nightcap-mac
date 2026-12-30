// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace nightcap::runtime {

inline constexpr char kLaunchWrappedVariable[] = "NIGHTCAP_LAUNCH_WRAPPED";
// Arguments travel here so a join link stays off command lines every process can read.
inline constexpr char kLaunchArgumentsVariable[] = "NIGHTCAP_LAUNCH_ARGUMENTS";
// A wrapper such as gamescope kills what its game leaves behind, so restarts go to the Nightcap outside it.
inline constexpr char kLaunchSupervisorVariable[] = "NIGHTCAP_LAUNCH_SUPERVISOR_FD";
inline constexpr std::string_view kCommandPlaceholder = "%command%";

struct LaunchVariable {
    std::string name;
    std::string value;
    bool enabled = true;

    bool operator==(const LaunchVariable&) const = default;
};

std::expected<std::vector<std::string>, std::string> SplitCommandLine(std::string_view text);
std::string JoinCommandLine(std::span<const std::string> words);
// `command` goes at %command%, or after the wrapper's last word.
std::vector<std::string> WrapCommand(std::span<const std::string> wrapper, std::span<const std::string> command);

// One NAME=value a line; a line starting with # is switched off.
std::vector<LaunchVariable> ParseLaunchVariables(std::string_view text, std::vector<std::string>* problems = nullptr);
std::string FormatLaunchVariables(std::span<const LaunchVariable> variables);
// Rewrites only the index-th variable's line (index -1: the one with this name, else a new line at the end), so
// comments and other lines stay as written. nullopt removes it.
std::string EditLaunchVariables(std::string_view text, int index, const std::optional<LaunchVariable>& variable);
bool IsVariableName(std::string_view name);
bool IsManagedVariable(std::string_view name);

std::string FindProgram(std::string_view program, std::string_view search_path);

bool HasProgram(std::span<const std::string> wrapper, std::string_view program);
// Adds `program` before %command%, or at the end; or takes every word naming it out.
std::vector<std::string> WithProgram(std::span<const std::string> wrapper, std::string_view program, bool on);

struct GamescopeOptions {
    int width = 0;
    int height = 0;
    int output_width = 0;
    int output_height = 0;
    std::string scaler;
    bool fullscreen = false;

    bool operator==(const GamescopeOptions&) const = default;
};

std::optional<GamescopeOptions> ReadGamescope(std::span<const std::string> wrapper);
// Rewrites gamescope's words, up to its --, keeping options this doesn't know; nullopt takes gamescope out.
std::vector<std::string> WithGamescope(std::span<const std::string> wrapper,
                                       const std::optional<GamescopeOptions>& options);

// The gamescope word of the wrapper, as written; empty without one.
std::string GamescopeProgram(std::span<const std::string> wrapper);
// True when `gamescope --version` output names 3.17.3 or newer, the first to show the cursor a Wayland client sets.
bool GamescopeShowsWaylandCursors(std::string_view version_output);
// Adds --expose-wayland, --force-grab-cursor and a day's --hide-cursor-delay to gamescope's options where missing, so
// the game runs on gamescope's Wayland with its cursor shown and held.
std::vector<std::string> WithGamescopeWaylandCursor(std::span<const std::string> wrapper);

}
