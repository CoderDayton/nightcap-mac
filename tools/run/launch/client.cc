// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "launch/client.h"

#include <unistd.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cookie_storage.h"
#ifdef NIGHTCAP_HAS_UPDATER
#include "launch/installed.h"
#endif
#include "launch/relaunch.h"
#include "mac_libraries.h"
#include "nightcap/darwin/appkit.h"
#include "nightcap/darwin/core_pinning.h"
#include "nightcap/darwin/coreaudio.h"
#include "nightcap/darwin/forcefeedback.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/iokit.h"
#include "nightcap/darwin/libobjc.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/darwin/memory_report.h"
#include "nightcap/diagnostics/crash_report.h"
#include "nightcap/instance/instance_dir.h"
#include "nightcap/perf/host_hardware.h"
#include "nightcap/runtime/process/quit.h"
#include "nightcap/runtime/roblox_cache.h"
#include "nightcap/runtime/text_file.h"
#include "studio/client_files.h"
#include "studio/hub.h"
#include "studio/links.h"
#include "studio/setup.h"

namespace nightcap::run {
namespace {

using MainFn = int (*)(int, char**, char**, char**);

const loader::Linker* g_linker = nullptr;

std::optional<diagnostics::CodePlace> locate_in_client(std::uintptr_t address) {
    const auto info = g_linker->describe_address(address);
    if (!info) return std::nullopt;
    return diagnostics::CodePlace{info->library, address - info->base, info->symbol};
}

void use_roblox_temporary_directory(const runtime::Paths& paths, bool studio, bool child) {
    if (child) {
        // A child has its parent's.
        const auto parent = instance::InstanceDir::from_environment();
        studio = parent && parent->path() == paths.state_root() / "studio";
    }
    const std::filesystem::path directory =
        studio ? runtime::StudioTemporaryRoot(paths) : runtime::RobloxTemporaryRoot(paths);
    if (const auto made = runtime::EnsurePrivateDirectory(directory); !made) {
        std::fprintf(stderr, "[nightcap] Roblox keeps its downloads in /tmp: %s\n", made.error().message.c_str());
        return;
    }
    if (!child) runtime::RemoveEmptyContentProviders(directory / "Roblox");
    darwin::set_temporary_directory(directory);
}

// How the client starts another program of its own, and where their Mach messages meet.
void set_up_children(const Start& start) {
    std::vector<std::string> runner{self_program(), "--child"};
    if (start.options.unbound_calls_return_zero) runner.push_back("--continue");
    if (start.headless) runner.push_back("--headless");
    if (start.options.system_root) {
        runner.push_back("--system-root");
        runner.push_back(std::filesystem::absolute(*start.options.system_root).string());
    }
    darwin::set_spawn_runner(std::move(runner));
    if (const auto dir = instance::InstanceDir::from_environment()) {
        const bool hosted_elsewhere = start.studio && !start.command.child && start_studio_hub(self_program());
        darwin::set_mach_session(dir->sockets(), start.command.child || hosted_elsewhere);
        // Studio's helpers, its crash handler among them, are in its instance folder too.
        const bool studio_family = start.studio || dir->path() == start.paths.state_root() / "studio";
        if (studio_family && (start.command.child || hosted_elsewhere)) keep_studio_hub(self_program(), *dir);
    }
}

void start_client_audio(const Running& running) {
    darwin::AudioDevices audio;
    if (running.session) {
        const config::AudioSettings& chosen = running.session->settings.audio;
        audio = {chosen.output_device, chosen.input_device};
    }
    darwin::start_audio(audio);
}

void offer_video_memory(bool child) {
    const std::uint64_t video_memory = perf::texture_budget_bytes(perf::host_memory_bytes());
    darwin::set_video_memory_size(video_memory);
    if (!child && !darwin::metal_offered()) {
        std::fprintf(stderr, "[nightcap] OpenGL video memory: %llu MiB\n",
                     static_cast<unsigned long long>(video_memory >> 20));
    }
}

void set_up_windows(const Start& start) {
    if (start.headless) return;
    // A child's windows are not the game's, and Studio remembers its own, so only the Player's session keeps geometry.
    std::filesystem::path window_state;
    if (!start.command.child && !start.studio) window_state = start.paths.state_root() / "window-state.json";
    darwin::set_appkit_backend(
        darwin::appkit::make_sdl_backend(window_state, start.paths.cache_root() / "studio/window-colors"));
}

std::filesystem::path open_bundle(const Start& start) {
    const std::filesystem::path bundle =
        std::filesystem::canonical(start.executable).parent_path().parent_path().parent_path();
    if (bundle.extension() == ".app") {
        darwin::set_main_bundle_path(bundle.string());
        // Nightcap owns client updates; without its updater the client never replaces its own bundle.
        if (!start.studio) {
            darwin::set_hidden_files(
                {(bundle / "Contents/MacOS/RobloxPlayerInstaller.app/Contents/MacOS/RobloxPlayerInstaller").string()});
        }
    }
    return bundle;
}

}

bool find_client([[maybe_unused]] Start& start, [[maybe_unused]] Running& running) {
#ifdef NIGHTCAP_HAS_UPDATER
    if (!start.installed) return true;
    start.executable = start.studio ? installed_studio(start.paths)
                                    : installed_client(start.environment, start.paths, start.update_here);
    if (start.executable.empty()) {
        if (start.studio) {
            // The message waits for its reader, and Studio has to be free to start once it's installed.
            running.session.reset();
            show_studio_failure(start.environment, start.headless,
                                "Roblox Studio isn't installed. Open Nightcap, switch to Studio and install it.");
        }
        return false;
    }
    // The client calls into frameworks Nightcap has not finished.
    start.options.unbound_calls_return_zero = true;
    if (!start.options.system_root) start.options.system_root = installed_system_root();
#endif
    return true;
}

std::optional<Client> load_client(Start& start, const Running& running) {
    const std::optional<Session>& session = running.session;
    if (start.studio) set_studio_executable(std::filesystem::absolute(start.executable).string());
    set_up_children(start);
    use_roblox_temporary_directory(start.paths, start.studio, start.command.child);
    start.options.unbound_data = [](std::string_view symbol) { return darwin::missing_class_address(symbol); };
    if (start.studio) start.options.replacements = darwin::appkit::studio_replacements();
    darwin::attach_thread();
    if (start.studio) choose_studio_title_bar(studio_settings(running));
    start_client_audio(running);
    loader::Linker& linker = *new loader::Linker(start.options);
    offer_video_memory(start.command.child);
    add_mac_libraries(linker);
    set_up_windows(start);
    if (session && session->settings.input.controller_deadzone > 0) {
        darwin::set_stick_deadzone(session->settings.input.controller_deadzone / 100.0);
        std::fprintf(stderr, "[gamepad] stick deadzone %d%%\n", session->settings.input.controller_deadzone);
    }
    darwin::attach_objc(linker);
    if (const Result<void> loaded = linker.load_executable(start.executable); !loaded) {
        std::fprintf(stderr, "nightcap: %s\n", loaded.error().message.c_str());
        return std::nullopt;
    }
    std::fprintf(stderr, "[nightcap] %zu unbound imports, %zu weak imports bound to 0\n",
                 linker.unbound_imports().size(), linker.weak_null_imports().size());
    darwin::set_loaded_images(linker.images());
    if (session && !start.studio && session->settings.vr.mode != config::VrMode::kOff) {
        std::fputs("[vr] VR is off in this version; starting on the desktop\n", stderr);
    }
    darwin::set_linker(&linker);
    g_linker = &linker;
    diagnostics::InstallCrashReport(
        {.handled = darwin::raise_mach_exception,
         .dying = darwin::raise_mach_crash,
         .locate = locate_in_client,
         .quitting = darwin::app_quit_asked});
    runtime::InstallQuitSignals(quit_app, darwin::chain_host_handler);
    return Client{linker, open_bundle(start)};
}

int run_client(const Start& start, const Client& client) {
    darwin::KeepMainThreadOnPerformanceCoresAfter(std::chrono::seconds(10));
    if (const char* report = std::getenv("NIGHTCAP_MEMORY_REPORT"); report != nullptr) {
        std::fprintf(stderr, "[memory] client image at %#llx\n",
                     static_cast<unsigned long long>(client.linker.images().front().header_address));
        darwin::StartMemoryReport(static_cast<unsigned>(std::strtoul(report, nullptr, 10)));
    }

    std::string executable = start.executable.string();
    std::vector<char*> args(start.argv + start.first, start.argv + start.argc);
    if (start.installed) args.push_back(executable.data());
    // A published place goes to Studio as Studio passes one to another copy of itself.
    std::vector<std::string> task;
    if (start.command.place_id > 0) {
        task = {"-task",       "EditPlace",
                "-placeId",    std::to_string(start.command.place_id),
                "-universeId", std::to_string(start.command.universe_id)};
    }
    for (std::string& argument : task) args.push_back(argument.data());
    args.push_back(nullptr);
    const int count = static_cast<int>(args.size()) - 1;
    // Not main's envp: start_session's setenv calls may have moved the block.
    char** const variables = environ;
    if (const Result<void> initialized = client.linker.run_initializers(count, args.data(), variables); !initialized) {
        std::fprintf(stderr, "nightcap: %s\n", initialized.error().message.c_str());
        return 1;
    }
    const auto entry = client.linker.entry_address();
    if (!entry) {
        std::fputs("nightcap: the executable has no entry point\n", stderr);
        return 1;
    }
    std::string path_arg = "executable_path=" + start.executable.string();
    char* apple[] = {path_arg.data(), nullptr};
    const int status = reinterpret_cast<MainFn>(*entry)(count, args.data(), variables, apple);
    if (start.studio) {
        flush_cookie_storage();
        darwin::flush_user_defaults();
    }
    std::fflush(nullptr);
    return status;
}

}
