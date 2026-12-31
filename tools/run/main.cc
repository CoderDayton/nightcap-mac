// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <clocale>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>

#include "launch/client.h"
#include "launch/desktop.h"
#include "launch/relaunch.h"
#include "launch/running.h"
#include "launch/start.h"
#include "nightcap/diagnostics/session_log.h"
#include "nightcap/diagnostics/support_bundle.h"
#include "nightcap/instance/spawn.h"
#include "nightcap/network/proxy.h"
#include "nightcap/runtime/build_info.h"
#include "nightcap/runtime/cli/options.h"
#include "nightcap/runtime/env.h"
#include "nightcap/runtime/paths.h"
#include "nightcap/runtime/process/launch_policy.h"
#include "player/setup.h"
#include "studio/hub.h"
#include "studio/setup.h"

namespace nightcap::run {
namespace {

// Nightcap starts itself for some jobs beside the client. The exit status when this process is one of them.
std::optional<int> run_as_helper() {
    if (const char* ready = std::getenv(kStudioHubVariable); ready != nullptr) {
        const int pipe = std::atoi(ready);
        unsetenv(kStudioHubVariable);
        return run_studio_hub(pipe);
    }
    const std::string watch_variable(diagnostics::kSupportWatchVariable);
    if (std::getenv(watch_variable.c_str()) != nullptr) {
        const std::string log_variable(diagnostics::kSupportLogVariable);
        const char* log = std::getenv(log_variable.c_str());
        const std::string source_log = log != nullptr ? log : "";
        unsetenv(watch_variable.c_str());
        unsetenv(log_variable.c_str());
        return diagnostics::RunSupportBundleWatcher(runtime::ProcessEnvironment(), diagnostics::kSupportWatchFd,
                                                    source_log);
    }
    return std::nullopt;
}

// The exit status of a command that starts no client.
std::optional<int> run_command(const runtime::CommandLineOptions& command, const runtime::Environment& environment,
                               const runtime::Paths& paths) {
    switch (command.mode) {
    case runtime::CommandMode::kHelp: std::fputs(runtime::CommandLineUsage().c_str(), stdout); return 0;
    case runtime::CommandMode::kVersion:
        std::printf("nightcap-mac %s\n", runtime::FormatBuildVersion(runtime::CurrentBuildInfo()).c_str());
        return 0;
    case runtime::CommandMode::kLauncher: return open_launcher(environment, paths, command.launcher_page);
    case runtime::CommandMode::kDesktopSetup: return set_up_desktop(environment, paths, command);
    case runtime::CommandMode::kStudioMcp:
    case runtime::CommandMode::kRun: break;
    }
    return std::nullopt;
}

int start_client(Start& start, const runtime::LaunchPolicyReport& policy) {
    if (const std::optional<int> status = settle_start(start)) return *status;
    Running running;
    if (const std::optional<int> status =
            start.command.child ? join_parent(start, running, policy) : begin_session(start, running, policy)) {
        return *status;
    }
    if (!find_client(start, running)) return 1;
    const std::optional<Client> client = load_client(start, running);
    if (!client) return 1;
    // A child of the Player, such as its crash handler, needs neither.
    if (start.studio) {
        if (!set_up_studio(start, running, client->bundle)) return 1;
    } else if (running.session) {
        if (!set_up_player(start, running, client->bundle)) return 1;
    }
    running.exit_report.status = run_client(start, *client);
    return running.exit_report.status;
}

}
}

int main(int argc, char** argv) {
    using namespace nightcap;
    // A Mac program starts in "C". The AppImage's preloaded library has already switched to the user's locale,
    // where the English dates of cookies don't parse and the sign-in is never saved.
    std::setlocale(LC_ALL, "C");
    if (argc >= 2 && std::string_view(argv[1]) == diagnostics::kSessionLogWriterFlag) {
        return diagnostics::RunSessionLogWriter(argc, argv);
    }
    // A restart hands on the environment, where a proxy added at the last start may since be off.
    if (std::getenv(network::kProxyAddedVariable) != nullptr) {
        unsetenv("HTTPS_PROXY");
        unsetenv(network::kProxyAddedVariable);
    }
    run::take_launch_handoff(argc, argv);
    run::this_launch() = instance::this_launch(argc, argv);
    if (const std::optional<int> status = run::run_as_helper()) return *status;

    const runtime::LaunchPolicyReport policy = runtime::ApplyLaunchPolicy();
    run::keep_launch_environment();
    const runtime::CommandLineParseResult parsed = runtime::ParseCommandLine(argc, argv);
    if (!parsed) {
        std::fprintf(stderr, "nightcap: %s\n%s", parsed.error.c_str(), runtime::CommandLineUsage().c_str());
        return 2;
    }
    const runtime::ProcessEnvironment environment;
    const runtime::Paths paths = runtime::Paths::FromEnvironment(environment);
    if (const std::optional<int> status = run::run_command(parsed.options, environment, paths)) return *status;
    run::Start start{.environment = environment, .paths = paths, .command = parsed.options, .argc = argc, .argv = argv};
    return run::start_client(start, policy);
}
