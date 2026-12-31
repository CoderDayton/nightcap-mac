// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "launch/running.h"

#include <cstddef>
#include <cstdio>
#include <string>

#include "cookie_storage.h"
#include "launch/desktop.h"
#include "launch/links.h"
#include "launch/performance.h"
#include "launch/relaunch.h"
#include "nightcap/darwin/appkit.h"
#include "nightcap/darwin/forcefeedback.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/instance/launch_link.h"
#include "studio/instances.h"
#include "studio/links.h"

namespace nightcap::run {
namespace {

void report_launch_policy(const runtime::LaunchPolicyReport& report) {
    for (const std::string& note : report.notes) std::fprintf(stderr, "[nightcap] launch: %s\n", note.c_str());
    for (const std::string& problem : report.problems)
        std::fprintf(stderr, "[nightcap] launch problem: %s\n", problem.c_str());
}

}

void on_client_exit(int status) {
    flush_cookie_storage();
    darwin::flush_user_defaults();
    nightcap::session::GameWatch::SavePlayTime();
    diagnostics::ReportClientExit(status);
}

std::optional<int> join_parent(const Start& start, Running& running, const runtime::LaunchPolicyReport& policy) {
    // A child shares its parent's lock and log, so it needs a live parent.
    const std::optional<instance::InstanceDir> parent = instance::InstanceDir::from_environment();
    if (start.studio && parent) keep_studio_lock(*parent);
    const Result<bool> held = parent ? instance::lock_held(parent->lock_path()) : Result<bool>(false);
    if (!held || !*held) {
        std::fputs("nightcap: --child needs a running Nightcap to belong to\n", stderr);
        return 1;
    }
    // Roblox's crash handler uploads every report and has no switch to stop it; reports stay local.
    if (start.executable.filename() == "RobloxCrashHandler") darwin::set_network_denied(true);
    report_launch_policy(policy);
    if (!start.studio) return std::nullopt;

    // While this process has one thread.
    darwin::prepare_metal_drivers();
    // Studio takes none of the saved performance settings.
    if (!start_performance({}, running.performance)) return 1;
    darwin::set_opened_link_observer(note_opened_link);
    darwin::set_open_url_source(take_studio_sign_ins);
    if (!runs_a_test({start.argv + start.first, static_cast<std::size_t>(start.argc - start.first)})) {
        darwin::set_open_file_source(take_studio_places);
        answer_when_first_closes(*parent);
    }
    return std::nullopt;
}

std::optional<int> begin_session(Start& start, Running& running, const runtime::LaunchPolicyReport& policy) {
    const runtime::CommandLineOptions& command = start.command;
    std::optional<Session>& session = running.session;
    bool forwarded = false;
    session = start_session(
        start.environment, start.paths, &start.headless, start.link, &forwarded, start.studio,
        command.place_id > 0 ? instance::studio_edit_link({command.place_id, command.universe_id}) : std::string());
    if (!session) return forwarded ? 0 : 1;
    if (start.studio) share_studio_lock(session->lock);
    // While this process has one thread, and after the session log takes stderr.
    darwin::prepare_metal_drivers();
    if (!start.studio) sync_app_menu(start.environment, start.paths, session->settings, start.headless);
    session->support_watch = diagnostics::WatchForFailure(self_program(), session->log, start.headless);
    if (session->support_watch) darwin::set_exit_observer(on_client_exit);
    report_launch_policy(policy);
    if (!start_performance(session->settings, running.performance)) return 1;
    if (start.studio) darwin::set_open_file_source(take_studio_places);
    darwin::set_open_url_source(start.studio ? take_studio_sign_ins : take_launch_links);
    darwin::set_opened_link_observer(note_opened_link);
    return std::nullopt;
}

}
