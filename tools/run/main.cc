// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <clocale>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "account_switch.h"
#include "client_flags.h"
#include "cookie_storage.h"
#include "launch/desktop.h"
#include "launch/dialogs.h"
#ifdef NIGHTCAP_HAS_UPDATER
#include "launch/installed.h"
#endif
#include "launch/links.h"
#include "launch/performance.h"
#include "launch/relaunch.h"
#include "launch/session.h"
#include "launch/wrapper.h"
#include "mac_libraries.h"
#include "nightcap/config/load.h"
#include "nightcap/darwin/appkit.h"
#include "nightcap/darwin/core_pinning.h"
#include "nightcap/darwin/coreaudio.h"
#include "nightcap/darwin/coregraphics.h"
#include "nightcap/darwin/forcefeedback.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/iokit.h"
#include "nightcap/darwin/libobjc.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/darwin/memory_report.h"
#include "nightcap/darwin/security.h"
#ifdef NIGHTCAP_HAS_DESKTOP_GIO
#include "nightcap/desktop/appearance.h"
#endif
#include "nightcap/diagnostics/crash_report.h"
#include "nightcap/diagnostics/session_log.h"
#include "nightcap/diagnostics/support_bundle.h"
#include "nightcap/instance/instance_dir.h"
#include "nightcap/instance/instance_lock.h"
#include "nightcap/instance/launch_link.h"
#include "nightcap/instance/spawn.h"
#include "nightcap/loader/linker.h"
#include "nightcap/network/proxy.h"
#include "nightcap/perf/host_hardware.h"
#include "nightcap/perf/launch_performance.h"
#ifdef NIGHTCAP_HAS_PLATFORM
#include "nightcap/platform/application.h"
#endif
#include "nightcap/runtime/build_info.h"
#include "nightcap/runtime/cli/options.h"
#include "nightcap/runtime/env.h"
#include "nightcap/runtime/helper_program.h"
#include "nightcap/runtime/launch_options.h"
#include "nightcap/runtime/paths.h"
#include "nightcap/runtime/process/launch_policy.h"
#include "nightcap/runtime/process/quit.h"
#include "nightcap/runtime/roblox_cache.h"
#include "nightcap/runtime/text_file.h"
#include "nightcap/session/game_watch.h"
#include "nightcap/session/live_config.h"
#ifdef NIGHTCAP_HAS_UPDATER
#include "nightcap/update/client.h"
#endif
#include "player/client_files.h"
#include "player/live.h"
#include "player/scene.h"
#include "studio/client_files.h"
#include "studio/instances.h"
#include "studio/links.h"
#include "studio_hub.h"
#include "studio_mcp.h"

using namespace nightcap::run;

namespace {

using MainFn = int (*)(int, char**, char**, char**);

const nightcap::loader::Linker* g_linker = nullptr;

std::optional<nightcap::diagnostics::CodePlace> locate_in_client(std::uintptr_t address) {
    const auto info = g_linker->describe_address(address);
    if (!info) return std::nullopt;
    return nightcap::diagnostics::CodePlace{info->library, address - info->base, info->symbol};
}

void on_client_exit(int status) {
    nightcap::run::flush_cookie_storage();
    nightcap::darwin::flush_user_defaults();
    nightcap::session::GameWatch::SavePlayTime();
    nightcap::diagnostics::ReportClientExit(status);
}

void report_launch_policy(const nightcap::runtime::LaunchPolicyReport& report) {
    for (const std::string& note : report.notes) std::fprintf(stderr, "[nightcap] launch: %s\n", note.c_str());
    for (const std::string& problem : report.problems)
        std::fprintf(stderr, "[nightcap] launch problem: %s\n", problem.c_str());
}

void use_roblox_temporary_directory(const nightcap::runtime::Paths& paths, bool studio, bool child) {
    if (child) {
        // A child has its parent's.
        const auto parent = nightcap::instance::InstanceDir::from_environment();
        studio = parent && parent->path() == paths.state_root() / "studio";
    }
    const std::filesystem::path directory =
        studio ? nightcap::runtime::StudioTemporaryRoot(paths) : nightcap::runtime::RobloxTemporaryRoot(paths);
    if (const auto made = nightcap::runtime::EnsurePrivateDirectory(directory); !made) {
        std::fprintf(stderr, "[nightcap] Roblox keeps its downloads in /tmp: %s\n", made.error().message.c_str());
        return;
    }
    if (!child) nightcap::runtime::RemoveEmptyContentProviders(directory / "Roblox");
    nightcap::darwin::set_temporary_directory(directory);
}

}  // namespace

int main(int argc, char** argv, char** envp) {
    // A Mac program starts in "C". The AppImage's preloaded library has already switched to the user's locale,
    // where the English dates of cookies don't parse and the sign-in is never saved.
    std::setlocale(LC_ALL, "C");
    if (argc >= 2 && std::string_view(argv[1]) == nightcap::diagnostics::kSessionLogWriterFlag) {
        return nightcap::diagnostics::RunSessionLogWriter(argc, argv);
    }
    // A restart hands on the environment, where a proxy added at the last start may since be off.
    if (std::getenv(nightcap::network::kProxyAddedVariable) != nullptr) {
        unsetenv("HTTPS_PROXY");
        unsetenv(nightcap::network::kProxyAddedVariable);
    }
    take_launch_handoff(argc, argv);
    nightcap::instance::LaunchCommand& launch = this_launch();
    launch = nightcap::instance::this_launch(argc, argv);
    if (const char* ready = std::getenv(nightcap::run::kStudioHubVariable); ready != nullptr) {
        const int pipe = std::atoi(ready);
        unsetenv(nightcap::run::kStudioHubVariable);
        return nightcap::run::run_studio_hub(pipe);
    }
    const std::string watch_variable(nightcap::diagnostics::kSupportWatchVariable);
    if (std::getenv(watch_variable.c_str()) != nullptr) {
        const std::string log_variable(nightcap::diagnostics::kSupportLogVariable);
        const char* log = std::getenv(log_variable.c_str());
        const std::string source_log = log != nullptr ? log : "";
        unsetenv(watch_variable.c_str());
        unsetenv(log_variable.c_str());
        return nightcap::diagnostics::RunSupportBundleWatcher(nightcap::runtime::ProcessEnvironment(),
                                                              nightcap::diagnostics::kSupportWatchFd, source_log);
    }
    const nightcap::runtime::LaunchPolicyReport launch_policy = nightcap::runtime::ApplyLaunchPolicy();
    keep_launch_environment();
    nightcap::loader::LoadOptions options;
    options.unresolved = nightcap::loader::UnresolvedPolicy::kStub;
    const nightcap::runtime::CommandLineParseResult parsed = nightcap::runtime::ParseCommandLine(argc, argv);
    if (!parsed) {
        std::fprintf(stderr, "nightcap: %s\n%s", parsed.error.c_str(), nightcap::runtime::CommandLineUsage().c_str());
        return 2;
    }
    const nightcap::runtime::CommandLineOptions& command = parsed.options;
    const nightcap::runtime::ProcessEnvironment environment;
    const nightcap::runtime::Paths paths = nightcap::runtime::Paths::FromEnvironment(environment);
    switch (command.mode) {
    case nightcap::runtime::CommandMode::kHelp:
        std::fputs(nightcap::runtime::CommandLineUsage().c_str(), stdout);
        return 0;
    case nightcap::runtime::CommandMode::kVersion:
        std::printf("nightcap-mac %s\n",
                    nightcap::runtime::FormatBuildVersion(nightcap::runtime::CurrentBuildInfo()).c_str());
        return 0;
    case nightcap::runtime::CommandMode::kLauncher: return open_launcher(environment, paths, command.launcher_page);
    case nightcap::runtime::CommandMode::kDesktopSetup: return set_up_desktop(environment, paths, command);
    case nightcap::runtime::CommandMode::kStudioMcp:
    case nightcap::runtime::CommandMode::kRun: break;
    }
    if (opens_launcher(command, environment, paths)) {
        return open_launcher(environment, paths, nightcap::runtime::LauncherPage::kHome);
    }
#ifdef NIGHTCAP_HAS_UPDATER
    // Roblox updates only in the launcher, which runs this start once it's done; with no launcher, it updates here.
    bool update_here = false;
    if (command.executable_index < 0 && !command.child && !command.studio &&
        !nightcap::runtime::enabled(environment, "NIGHTCAP_ISOLATED_CANARY") &&
        !nightcap::runtime::enabled(environment, nightcap::runtime::kFromLauncherVariable) && !game_running(paths) &&
        nightcap::update::check_startup_roblox(environment, paths) == nightcap::update::StartupRoblox::kUpdate) {
        std::vector<std::string> join(argv + 1, argv + argc);
        if (join.empty()) join.emplace_back("--play");
        const std::string pending = nightcap::runtime::EncodePendingJoin(join);
        if (command.window_mode != nightcap::runtime::WindowMode::kHeadless && !pending.empty() &&
            launcher_settings(environment, paths)) {
            std::fputs("[nightcap] Roblox needs an update first; opening the launcher\n", stderr);
            setenv(nightcap::runtime::kPendingJoinVariable, pending.c_str(), 1);
            return open_launcher(environment, paths, nightcap::runtime::LauncherPage::kHome);
        }
        update_here = true;
    }
#endif
    // Roblox Studio gets Nightcap's process setup but none of what exists for playing.
    const bool studio =
        command.studio || (command.executable_index >= 0 &&
                           std::filesystem::path(argv[command.executable_index]).filename() == "RobloxStudio");
    // launch.* is the game's; Studio keeps none of it.
    if (!command.child && !studio) {
        // Before the join link is cleared from argv and before Roblox loads.
        restart_with_local_proxy(environment, paths, argv);
        if (const std::optional<int> status = run_launch_options(environment, paths, argc, argv)) return *status;
    }
    if (studio && !command.child && command.mode == nightcap::runtime::CommandMode::kRun) {
        write_studio_mcp_launcher(environment, paths);
    }
    // A place is the last argument. Kept, a restart would hand it to the Studio that is closing.
    if (!command.place.empty()) launch.arguments.pop_back();
    // Only Nightcap's own: a program's arguments may hold the same words.
    if (command.place_id > 0) {
        for (const char* option : {"--place-id", "--universe-id"}) {
            const auto found = std::ranges::find(launch.arguments, option);
            if (found != launch.arguments.end()) launch.arguments.erase(found, found + 2);
        }
    }
    // A restart drops the link; without --play the bare command would open the launcher.
    if (launch.arguments.size() == 1) launch.arguments.emplace_back(studio ? "--studio" : "--play");
    // Studio keeps a Mac home, web profile and logs of its own: config.yaml is all it shares with the Player.
    if (studio || command.mode == nightcap::runtime::CommandMode::kStudioMcp) {
        const std::filesystem::path home = nightcap::runtime::StudioHome(paths);
        if (const nightcap::Result<void> made = nightcap::runtime::Paths::EnsureDirectory(home); !made) {
            std::fprintf(stderr, "nightcap: %s\n", made.error().message.c_str());
            if (studio && !command.child) {
                show_studio_failure(environment, command.window_mode == nightcap::runtime::WindowMode::kHeadless,
                                    made.error().message);
            }
            return 1;
        }
        nightcap::darwin::set_home_directory(nightcap::runtime::ResolvedStudioHome(paths));
        ::setenv(nightcap::runtime::kStudioWebProfileVariable, "1", 1);
    } else {
        // A Player opened from Studio inherits it.
        ::unsetenv(nightcap::runtime::kStudioWebProfileVariable);
    }
    if (command.mode == nightcap::runtime::CommandMode::kStudioMcp) {
#ifdef NIGHTCAP_HAS_UPDATER
        const std::filesystem::path executable = installed_studio(paths);
        if (executable.empty()) return 1;
        return nightcap::run::RunStudioMcp(executable, installed_system_root(),
                                           std::span(argv + 2, static_cast<std::size_t>(argc - 2)));
#else
        std::fputs("nightcap: --studio-mcp needs a build with the updater\n", stderr);
        return 1;
#endif
    }
    nightcap::runtime::ScrubCommandLineLaunchArguments(command, argc, argv);
    std::string apply_error;
    if (!nightcap::runtime::ApplyCommandLineEnvironment(command, &apply_error)) {
        std::fprintf(stderr, "nightcap: %s\n", apply_error.c_str());
        return 2;
    }
    for (const std::string& ignored : paths.ignored_overrides()) {
        std::fprintf(stderr, "[nightcap] ignoring %s: it must be an absolute path\n", ignored.c_str());
    }
    bool headless = command.window_mode == nightcap::runtime::WindowMode::kHeadless;
    const bool child = command.child;
    options.unbound_calls_return_zero = command.continue_unbound;
    if (!command.system_root.empty()) options.system_root = command.system_root;
    const std::string& link = studio && !command.place.empty() ? command.place : command.link;
    const bool installed = command.executable_index < 0;
    const int first = installed ? argc : command.executable_index;
#ifndef NIGHTCAP_HAS_UPDATER
    if (installed) {
        std::fputs(nightcap::runtime::CommandLineUsage().c_str(), stderr);
        return 2;
    }
#endif
    std::filesystem::path executable = installed ? std::filesystem::path{} : argv[first];
    // The Player leaves its sign-in in the keychain for Studio; separate keychains keep the two signed in apart.
    if (studio) nightcap::darwin::set_keychain_name("studio");
    // Qt places Studio's windows by the real displays; the Player keeps the single display it has always seen.
    if (studio) nightcap::darwin::use_host_displays(true);
#ifdef NIGHTCAP_HAS_DESKTOP_GIO
    if (studio) {
        nightcap::darwin::appkit::read_cursor_theme_with(nightcap::desktop::ReadDesktopCursorTheme);
        nightcap::darwin::appkit::read_double_click_time_with(nightcap::desktop::ReadDesktopDoubleClickTime);
    }
#endif
#ifdef NIGHTCAP_HAS_PLATFORM
    if (studio) nightcap::platform::UseStudioIdentity();
#endif

    std::optional<Session> session;
    nightcap::diagnostics::ExitReport exit_report;
    nightcap::perf::LaunchPerformance performance;
    std::unique_ptr<nightcap::session::GameWatch> game_watch;
    // After what it changes, so it stops first.
    std::unique_ptr<nightcap::session::LiveConfig> live_config;
    if (child) {
        // A child shares its parent's lock and log, so it needs a live parent.
        const std::optional<nightcap::instance::InstanceDir> parent =
            nightcap::instance::InstanceDir::from_environment();
        if (studio && parent) keep_studio_lock(*parent);
        const nightcap::Result<bool> held =
            parent ? nightcap::instance::lock_held(parent->lock_path()) : nightcap::Result<bool>(false);
        if (!held || !*held) {
            std::fputs("nightcap: --child needs a running Nightcap to belong to\n", stderr);
            return 1;
        }
        // Roblox's crash handler uploads every report and has no switch to stop it; reports stay local.
        if (executable.filename() == "RobloxCrashHandler") nightcap::darwin::set_network_denied(true);
        report_launch_policy(launch_policy);
        if (studio) {
            // While this process has one thread.
            nightcap::darwin::prepare_metal_drivers();
            // Studio takes none of the saved performance settings.
            if (!start_performance({}, performance)) return 1;
            nightcap::darwin::set_opened_link_observer(note_opened_link);
            nightcap::darwin::set_open_url_source(take_studio_sign_ins);
            if (!runs_a_test({argv + first, static_cast<std::size_t>(argc - first)})) {
                nightcap::darwin::set_open_file_source(take_studio_places);
                answer_when_first_closes(*parent);
            }
        }
    } else {
        bool forwarded = false;
        session = start_session(environment, paths, &headless, link, &forwarded, studio,
                                command.place_id > 0
                                    ? nightcap::instance::studio_edit_link({command.place_id, command.universe_id})
                                    : std::string());
        if (!session) return forwarded ? 0 : 1;
        if (studio) share_studio_lock(session->lock);
        // While this process has one thread, and after the session log takes stderr.
        nightcap::darwin::prepare_metal_drivers();
        if (!studio) sync_app_menu(environment, paths, session->settings, headless);
        session->support_watch = nightcap::diagnostics::WatchForFailure(self_program(), session->log, headless);
        if (session->support_watch) nightcap::darwin::set_exit_observer(on_client_exit);
        report_launch_policy(launch_policy);
        if (!start_performance(session->settings, performance)) return 1;
        if (studio) nightcap::darwin::set_open_file_source(take_studio_places);
        nightcap::darwin::set_open_url_source(studio ? take_studio_sign_ins : take_launch_links);
        nightcap::darwin::set_opened_link_observer(note_opened_link);
    }
#ifdef NIGHTCAP_HAS_UPDATER
    if (installed) {
        executable = studio ? installed_studio(paths) : installed_client(environment, paths, update_here);
        if (executable.empty()) {
            if (studio) {
                // The message waits for its reader, and Studio has to be free to start once it's installed.
                session.reset();
                show_studio_failure(environment, headless,
                                    "Roblox Studio isn't installed. Open Nightcap, switch to Studio and install it.");
            }
            return 1;
        }
        // The client calls into frameworks Nightcap has not finished.
        options.unbound_calls_return_zero = true;
        if (!options.system_root) options.system_root = installed_system_root();
    }
#endif

    if (studio) nightcap::run::set_studio_executable(std::filesystem::absolute(executable).string());

    std::vector<std::string> runner{self_program(), "--child"};
    if (options.unbound_calls_return_zero) runner.push_back("--continue");
    if (headless) runner.push_back("--headless");
    if (options.system_root) {
        runner.push_back("--system-root");
        runner.push_back(std::filesystem::absolute(*options.system_root).string());
    }
    nightcap::darwin::set_spawn_runner(std::move(runner));
    if (const auto dir = nightcap::instance::InstanceDir::from_environment()) {
        const bool hosted_elsewhere = studio && !child && nightcap::run::start_studio_hub(self_program());
        nightcap::darwin::set_mach_session(dir->sockets(), child || hosted_elsewhere);
    }

    use_roblox_temporary_directory(paths, studio, child);
    options.unbound_data = [](std::string_view symbol) { return nightcap::darwin::missing_class_address(symbol); };
    if (studio) options.replacements = nightcap::darwin::appkit::studio_replacements();
    nightcap::darwin::attach_thread();
    nightcap::darwin::AudioDevices audio;
    // Studio opens another place in a copy of itself, which reads no settings.
    const nightcap::config::StudioSettings* const studio_settings = session ? &session->settings.studio : nullptr;
    if (studio) nightcap::run::choose_studio_title_bar(studio_settings);
    if (session) audio = {session->settings.audio.output_device, session->settings.audio.input_device};
    nightcap::darwin::start_audio(audio);
    // Never destroyed: exit handlers and threads of the client still run its code after main returns.
    nightcap::loader::Linker& linker = *new nightcap::loader::Linker(options);
    const std::uint64_t video_memory = nightcap::perf::texture_budget_bytes(nightcap::perf::host_memory_bytes());
    nightcap::darwin::set_video_memory_size(video_memory);
    if (!child && !nightcap::darwin::metal_offered()) {
        std::fprintf(stderr, "[nightcap] OpenGL video memory: %llu MiB\n",
                     static_cast<unsigned long long>(video_memory >> 20));
    }
    nightcap::run::add_mac_libraries(linker);
    if (!headless) {
        // A child's windows are not the game's, and Studio remembers its own, so only the Player's session keeps geometry.
        std::filesystem::path window_state;
        if (!child && !studio) window_state = paths.state_root() / "window-state.json";
        nightcap::darwin::set_appkit_backend(
            nightcap::darwin::appkit::make_sdl_backend(window_state, paths.cache_root() / "studio/window-colors"));
    }
    if (session && session->settings.input.controller_deadzone > 0) {
        nightcap::darwin::set_stick_deadzone(session->settings.input.controller_deadzone / 100.0);
        std::fprintf(stderr, "[gamepad] stick deadzone %d%%\n", session->settings.input.controller_deadzone);
    }
    nightcap::darwin::attach_objc(linker);
    const nightcap::Result<void> loaded = linker.load_executable(executable);
    if (!loaded) {
        std::fprintf(stderr, "nightcap: %s\n", loaded.error().message.c_str());
        return 1;
    }
    std::fprintf(stderr, "[nightcap] %zu unbound imports, %zu weak imports bound to 0\n",
                 linker.unbound_imports().size(), linker.weak_null_imports().size());
    nightcap::darwin::set_loaded_images(linker.images());
    if (session && !studio && session->settings.vr.mode != nightcap::config::VrMode::kOff) {
        std::fputs("[vr] VR is off in this version; starting on the desktop\n", stderr);
    }
    nightcap::darwin::set_linker(&linker);
    g_linker = &linker;
    nightcap::diagnostics::InstallCrashReport(
        {.handled = nightcap::darwin::raise_mach_exception,
         .dying = nightcap::darwin::raise_mach_crash,
         .locate = locate_in_client,
         .quitting = nightcap::darwin::app_quit_asked});
    nightcap::runtime::InstallQuitSignals(quit_app, nightcap::darwin::chain_host_handler);
    const std::filesystem::path bundle =
        std::filesystem::canonical(executable).parent_path().parent_path().parent_path();
    if (bundle.extension() == ".app") {
        nightcap::darwin::set_main_bundle_path(bundle.string());
        // Nightcap owns client updates; without its updater the client never replaces its own bundle.
        if (!studio) {
            nightcap::darwin::set_hidden_files(
                {(bundle / "Contents/MacOS/RobloxPlayerInstaller.app/Contents/MacOS/RobloxPlayerInstaller").string()});
        }
    }
    if (session && !studio)
        nightcap::darwin::set_relaunch_handler(std::filesystem::absolute(executable).string(), keep_relaunch_link);
    // Studio restarts, and opens test servers and clients, by starting itself as a child, which needs the sign-in too.
    if (studio) {
        const std::filesystem::path auth = paths.data_root() / "studio" / "auth";
        nightcap::run::install_cookie_storage(environment, auth / "roblox.cookies.json", auth / "roblox.cookie", true);
        if (child) {
            nightcap::darwin::set_exit_observer([](int) {
                nightcap::run::flush_cookie_storage();
                nightcap::darwin::flush_user_defaults();
            });
        }
    }
    if (session) {
        if (!studio) {
            nightcap::run::install_cookie_storage(environment, paths);
            const auto proxy = nightcap::config::EffectiveProxy(session->settings);
            nightcap::darwin::set_local_proxy(nightcap::network::local_proxy_port(proxy).value_or(0));
        }
        // The client's AppStorage, as it finds it: Library under its HOME.
        if (const char* home = std::getenv("HOME"); !studio && home != nullptr && home[0] == '/') {
            nightcap::run::restart_on_account_change(
                std::filesystem::path(home) / "Library/Roblox/LocalStorage/appStorage.json", [] {
                    // The new process must read the sign-in the client just saved.
                    nightcap::run::flush_cookie_storage();
                    (void)restart_self();
                });
        }
        nightcap::darwin::set_exit_observer(on_client_exit);
    }
    if ((session || studio) && !headless) {
        nightcap::run::install_dialogs(environment);
        nightcap::run::install_desktop_handlers(studio);
#ifdef NIGHTCAP_HAS_DESKTOP_GIO
        if (studio && nightcap::instance::is_studio_sign_in_link(link)) nightcap::run::say_sign_in_ended();
#endif
    }
    if (session && !studio && !prepare_client_files(environment, paths, *session, bundle, headless)) return 1;
    if (studio) {
        nightcap::run::use_studio_mcp_launcher(paths);
        if (!nightcap::run::prepare_studio_flags(environment, paths, studio_settings, bundle, headless)) return 1;
    }
    if (session && !studio) {
        nightcap::run::set_up_scene(session->settings.graphics, bundle);
        game_watch = nightcap::run::watch_game(session->settings, paths, bundle, headless);
        auto started =
            nightcap::session::LiveConfig::Start(paths.config_file(), session->settings, session->file_settings,
                                                 [&performance, &game_watch](const nightcap::config::Settings& before,
                                                                             const nightcap::config::Settings& after) {
                                                     apply_live_settings(before, after, performance, *game_watch);
                                                 });
        if (started) {
            live_config = std::move(*started);
        } else {
            std::fprintf(stderr, "[nightcap] config changes need a restart: %s\n", started.error().message.c_str());
        }
    }
    nightcap::darwin::KeepMainThreadOnPerformanceCoresAfter(std::chrono::seconds(10));
    if (const char* report = std::getenv("NIGHTCAP_MEMORY_REPORT"); report != nullptr) {
        std::fprintf(stderr, "[memory] client image at %#llx\n",
                     static_cast<unsigned long long>(linker.images().front().header_address));
        nightcap::darwin::StartMemoryReport(static_cast<unsigned>(std::strtoul(report, nullptr, 10)));
    }

    std::string executable_arg = executable.string();
    std::vector<char*> args(argv + first, argv + argc);
    if (installed) args.push_back(executable_arg.data());
    // A published place goes to Studio as Studio passes one to another copy of itself.
    std::vector<std::string> task;
    if (command.place_id > 0) {
        task = {"-task",       "EditPlace",
                "-placeId",    std::to_string(command.place_id),
                "-universeId", std::to_string(command.universe_id)};
    }
    for (std::string& argument : task) args.push_back(argument.data());
    args.push_back(nullptr);
    const int count = static_cast<int>(args.size()) - 1;
    // start_session's setenv calls may have moved the block main was given.
    envp = environ;
    const nightcap::Result<void> initialized = linker.run_initializers(count, args.data(), envp);
    if (!initialized) {
        std::fprintf(stderr, "nightcap: %s\n", initialized.error().message.c_str());
        return 1;
    }
    const auto entry = linker.entry_address();
    if (!entry) {
        std::fputs("nightcap: the executable has no entry point\n", stderr);
        return 1;
    }
    std::string path_arg = "executable_path=" + executable.string();
    char* apple[] = {path_arg.data(), nullptr};
    const int status = reinterpret_cast<MainFn>(*entry)(count, args.data(), envp, apple);
    if (studio) {
        nightcap::run::flush_cookie_storage();
        nightcap::darwin::flush_user_defaults();
    }
    std::fflush(nullptr);
    exit_report.status = status;
    return status;
}
