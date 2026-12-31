// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "launch/start.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <vector>

#include "launch/desktop.h"
#ifdef NIGHTCAP_HAS_UPDATER
#include "launch/installed.h"
#endif
#include "launch/relaunch.h"
#include "launch/session.h"
#include "launch/wrapper.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/runtime/helper_program.h"
#ifdef NIGHTCAP_HAS_UPDATER
#include "nightcap/update/client.h"
#endif
#include "studio/client_files.h"
#include "studio/mcp.h"
#include "studio/setup.h"

namespace nightcap::run {
namespace {

#ifdef NIGHTCAP_HAS_UPDATER
// Roblox updates only in the launcher, which runs this start once it's done; with no launcher, it updates here.
std::optional<int> update_in_launcher(Start& start) {
    const runtime::CommandLineOptions& command = start.command;
    if (command.executable_index >= 0 || command.child || command.studio ||
        runtime::enabled(start.environment, "NIGHTCAP_ISOLATED_CANARY") ||
        runtime::enabled(start.environment, runtime::kFromLauncherVariable) || game_running(start.paths) ||
        update::check_startup_roblox(start.environment, start.paths) != update::StartupRoblox::kUpdate) {
        return std::nullopt;
    }
    std::vector<std::string> join(start.argv + 1, start.argv + start.argc);
    if (join.empty()) join.emplace_back("--play");
    const std::string pending = runtime::EncodePendingJoin(join);
    if (command.window_mode != runtime::WindowMode::kHeadless && !pending.empty() &&
        launcher_settings(start.environment, start.paths)) {
        std::fputs("[nightcap] Roblox needs an update first; opening the launcher\n", stderr);
        setenv(runtime::kPendingJoinVariable, pending.c_str(), 1);
        return open_launcher(start.environment, start.paths, runtime::LauncherPage::kHome);
    }
    start.update_here = true;
    return std::nullopt;
}
#endif

void drop_links_from_restarts(const Start& start) {
    std::vector<std::string>& arguments = this_launch().arguments;
    // A place is the last argument. Kept, a restart would hand it to the Studio that is closing.
    if (!start.command.place.empty()) arguments.pop_back();
    // Only Nightcap's own: a program's arguments may hold the same words.
    if (start.command.place_id > 0) {
        for (const char* option : {"--place-id", "--universe-id"}) {
            const auto found = std::ranges::find(arguments, option);
            if (found != arguments.end()) arguments.erase(found, found + 2);
        }
    }
    // A restart drops the link; without --play the bare command would open the launcher.
    if (arguments.size() == 1) arguments.emplace_back(start.studio ? "--studio" : "--play");
}

// Studio keeps a Mac home, web profile and logs of its own: config.yaml is all it shares with the Player.
bool choose_home(const Start& start) {
    if (!start.studio && start.command.mode != runtime::CommandMode::kStudioMcp) {
        // A Player opened from Studio inherits it.
        ::unsetenv(runtime::kStudioWebProfileVariable);
        return true;
    }
    if (const Result<void> made = runtime::Paths::EnsureDirectory(runtime::StudioHome(start.paths)); !made) {
        std::fprintf(stderr, "nightcap: %s\n", made.error().message.c_str());
        if (start.studio && !start.command.child) {
            show_studio_failure(start.environment, start.command.window_mode == runtime::WindowMode::kHeadless,
                                made.error().message);
        }
        return false;
    }
    darwin::set_home_directory(runtime::ResolvedStudioHome(start.paths));
    ::setenv(runtime::kStudioWebProfileVariable, "1", 1);
    return true;
}

int run_installed_studio_mcp([[maybe_unused]] const Start& start) {
#ifdef NIGHTCAP_HAS_UPDATER
    const std::filesystem::path executable = installed_studio(start.paths);
    if (executable.empty()) return 1;
    return RunStudioMcp(executable, installed_system_root(),
                        std::span(start.argv + 2, static_cast<std::size_t>(start.argc - 2)));
#else
    std::fputs("nightcap: --studio-mcp needs a build with the updater\n", stderr);
    return 1;
#endif
}

}

std::optional<int> settle_start(Start& start) {
    const runtime::CommandLineOptions& command = start.command;
    if (opens_launcher(command, start.environment, start.paths)) {
        return open_launcher(start.environment, start.paths, runtime::LauncherPage::kHome);
    }
#ifdef NIGHTCAP_HAS_UPDATER
    if (const std::optional<int> status = update_in_launcher(start)) return status;
#endif
    start.studio =
        command.studio || (command.executable_index >= 0 &&
                           std::filesystem::path(start.argv[command.executable_index]).filename() == "RobloxStudio");
    // launch.* is the game's; Studio keeps none of it.
    if (!command.child && !start.studio) {
        // Before the join link is cleared from argv and before Roblox loads.
        restart_with_local_proxy(start.environment, start.paths, start.argv);
        if (const std::optional<int> status =
                run_launch_options(start.environment, start.paths, start.argc, start.argv)) {
            return status;
        }
    }
    if (start.studio && !command.child && command.mode == runtime::CommandMode::kRun) {
        write_studio_mcp_launcher(start.environment, start.paths);
    }
    drop_links_from_restarts(start);
    if (!choose_home(start)) return 1;
    if (command.mode == runtime::CommandMode::kStudioMcp) return run_installed_studio_mcp(start);

    runtime::ScrubCommandLineLaunchArguments(command, start.argc, start.argv);
    std::string apply_error;
    if (!runtime::ApplyCommandLineEnvironment(command, &apply_error)) {
        std::fprintf(stderr, "nightcap: %s\n", apply_error.c_str());
        return 2;
    }
    for (const std::string& ignored : start.paths.ignored_overrides()) {
        std::fprintf(stderr, "[nightcap] ignoring %s: it must be an absolute path\n", ignored.c_str());
    }
    start.headless = command.window_mode == runtime::WindowMode::kHeadless;
    start.options.unresolved = loader::UnresolvedPolicy::kStub;
    start.options.unbound_calls_return_zero = command.continue_unbound;
    if (!command.system_root.empty()) start.options.system_root = command.system_root;
    start.link = start.studio && !command.place.empty() ? command.place : command.link;
    start.installed = command.executable_index < 0;
    start.first = start.installed ? start.argc : command.executable_index;
#ifndef NIGHTCAP_HAS_UPDATER
    if (start.installed) {
        std::fputs(runtime::CommandLineUsage().c_str(), stderr);
        return 2;
    }
#endif
    if (!start.installed) start.executable = start.argv[start.first];
    if (start.studio) use_studio_identity();
    return std::nullopt;
}

}
