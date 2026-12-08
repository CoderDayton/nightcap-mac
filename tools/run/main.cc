// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <dlfcn.h>
#include <fcntl.h>
#include <malloc.h>
#include <signal.h>

#include <atomic>
#include <chrono>
#include <thread>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unistd.h>
#include <vector>

#include "client_flags.h"
#include "patches/patches.h"
#include "update_prompt.h"
#include "nightcap/darwin/appkit.h"
#include "nightcap/darwin/carbon.h"
#include "nightcap/darwin/coregraphics.h"
#include "nightcap/darwin/iokit.h"
#include "nightcap/darwin/core_pinning.h"
#include "nightcap/darwin/memory_report.h"
#include "nightcap/darwin/coreaudio.h"
#include "nightcap/darwin/forcefeedback.h"
#include "nightcap/darwin/media.h"
#include "nightcap/darwin/security.h"
#include "nightcap/darwin/opengl.h"
#include "nightcap/darwin/systemconfiguration.h"
#include "nightcap/darwin/texture_overrides.h"
#ifdef NIGHTCAP_HAS_TEXTURE_OVERRIDES
#include "nightcap/graphics/texture_override.h"
#endif
#include "nightcap/darwin/coreservices.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/libobjc.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/darwin/usr_libs.h"
#include "nightcap/config/bootstrap.h"
#include "nightcap/config/client_settings.h"
#include "nightcap/config/config_file.h"
#include "nightcap/config/load.h"
#include "nightcap/instance/channel.h"
#include "nightcap/instance/instance_dir.h"
#include "nightcap/instance/instance_lock.h"
#include "nightcap/instance/launch_link.h"
#include "nightcap/instance/spawn.h"
#include "nightcap/loader/linker.h"
#include "nightcap/runtime/env.h"
#include "nightcap/runtime/paths.h"
#include "nightcap/desktop/app_menu.h"
#include "nightcap/desktop/dialog.h"
#include "nightcap/diagnostics/session_log.h"
#include "nightcap/diagnostics/support_bundle.h"
#include "nightcap/graphics/custom_font.h"
#include "nightcap/settings/replacements.h"
#include "nightcap/graphics/pacing.h"
#include "nightcap/graphics/present_mode_policy.h"
#include "nightcap/metal/layer.h"
#include "nightcap/network/fleasion.h"
#ifdef NIGHTCAP_HAS_SKY_PACK
#include "nightcap/settings/sky.h"
#endif
#include "nightcap/runtime/helper_program.h"
#include "cookie_storage.h"
#include "msaa_flags.h"
#include "thumbnail_flags.h"
#ifdef NIGHTCAP_HAS_VR
#include "vr_launch.h"
#endif
#include "nightcap/runtime/roblox_theme.h"
#include "nightcap/perf/cpu_cores.h"
#include "nightcap/perf/frame_rate.h"
#include "nightcap/perf/saved_graphics.h"
#include "nightcap/perf/game_mode.h"
#include "nightcap/perf/host_hardware.h"
#include "nightcap/perf/memory_watch.h"
#ifdef NIGHTCAP_HAS_DESKTOP_GIO
#include "nightcap/desktop/appearance.h"
#include "nightcap/desktop/browser.h"
#include "nightcap/desktop/notification.h"
#endif
#ifdef NIGHTCAP_HAS_NETWORK_GIO
#include "nightcap/network/system_proxy.h"
#endif
#include "nightcap/runtime/roblox_cache.h"
#include "nightcap/runtime/cli/options.h"
#include "nightcap/runtime/build_info.h"
#ifdef NIGHTCAP_HAS_UPDATER
#include "nightcap/update/client.h"
#endif
#include "nightcap/runtime/process/launch_policy.h"
#include "nightcap/runtime/text_file.h"
#include "nightcap/session/client_log.h"
#include "nightcap/session/join_log.h"
#include "nightcap/session/live_config.h"
#include "nightcap/session/server_history.h"
#ifdef NIGHTCAP_HAS_DISCORD_RPC
#include "nightcap/session/discord_presence.h"
#endif
#ifdef NIGHTCAP_HAS_SERVER_INFO_OVERLAY
#include "nightcap/session/server_info_overlay.h"
#endif
#ifdef NIGHTCAP_HAS_ONLINE_LOOKUPS
#include "nightcap/network/http_client.h"
#endif
#include "nightcap/session/game_server.h"

namespace {

using MainFn = int (*)(int, char**, char**, char**);

const nightcap::loader::Linker* g_linker = nullptr;

std::vector<std::string> g_launch_environment;
nightcap::instance::LaunchCommand g_this_launch;
std::weak_ptr<nightcap::instance::Channel> g_channel;
std::vector<std::string> g_unbrokered_links;
bool g_relaunch_pending = false;
std::optional<nightcap::desktop::DialogHelper> g_alert_dialogs;
// The CPU set before performance.cpu_cores, once the limit is on.
cpu_set_t g_cpus_before_limit;
std::atomic<bool> g_cpus_limited{false};

// A Nightcap started from this one inherits the forking thread's CPU set, so it gets the set from before the limit
// and applies its own settings to that.
nightcap::Result<void> spawn_with_cpus_before_limit(const nightcap::instance::LaunchCommand& command) {
    if (!g_cpus_limited.load(std::memory_order_acquire)) return nightcap::instance::spawn_after_exit(command);
    nightcap::Result<void> started;
    nightcap::perf::WithThreadCpus(g_cpus_before_limit,
                                   [&] { started = nightcap::instance::spawn_after_exit(command); });
    return started;
}

std::optional<std::size_t> ask_alert(const nightcap::darwin::AlertRequest& alert) {
    if (!g_alert_dialogs) return std::nullopt;
    return g_alert_dialogs->Ask(alert.message, alert.informative, alert.buttons);
}

std::string self_program() {
    const char* self = std::getenv("NIGHTCAP_RUN_BIN");
    return self != nullptr && self[0] == '/' && access(self, X_OK) == 0
               ? std::string(self)
               : std::filesystem::read_symlink("/proc/self/exe").string();
}

std::vector<std::string> take_launch_links() {
    std::vector<std::string> links = std::exchange(g_unbrokered_links, {});
    if (const std::shared_ptr<nightcap::instance::Channel> channel = g_channel.lock()) {
        for (std::string& queued : channel->take_links()) links.push_back(std::move(queued));
    }
    return links;
}

void open_after_exit(std::string link) {
    const std::string self = self_program();
    std::fflush(nullptr);
    const nightcap::Result<void> started =
        spawn_with_cpus_before_limit({self, {self, std::move(link)}, g_launch_environment, {}});
    if (!started) {
        std::fprintf(stderr, "nightcap: cannot restart for the join link: %s\n", started.error().message.c_str());
    }
}

constexpr std::chrono::seconds kQuitGrace{15};

void quit_app() {
    static std::atomic<bool> asked{false};
    if (asked.exchange(true)) return;
    nightcap::darwin::request_app_quit();
    std::thread([] {
        std::this_thread::sleep_for(kQuitGrace);
        std::fprintf(stderr, "[nightcap] the client did not quit within %llds, so Nightcap ends it\n",
                     static_cast<long long>(kQuitGrace.count()));
        std::fflush(nullptr);
        ::_exit(0);
    }).detach();
}

int g_quit_signal_write = -1;

void on_quit_signal(int) {
    const int saved = errno;
    const char byte = 'q';
    (void)!::write(g_quit_signal_write, &byte, 1);
    errno = saved;
}

void install_quit_signals() {
    int ends[2];
    if (::pipe2(ends, O_CLOEXEC) != 0) return;
    ::fcntl(ends[1], F_SETFL, O_NONBLOCK);
    g_quit_signal_write = ends[1];
    std::thread([read_end = ends[0]] {
        for (int seen = 0;;) {
            char byte;
            const ssize_t n = ::read(read_end, &byte, 1);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return;
            if (++seen == 1) {
                std::fputs("[nightcap] quitting on a signal\n", stderr);
                quit_app();
            } else {
                std::fputs("[nightcap] a second signal, so Nightcap ends now\n", stderr);
                std::fflush(nullptr);
                ::_exit(0);
            }
        }
    }).detach();
    struct sigaction action{};
    action.sa_handler = on_quit_signal;
    action.sa_flags = SA_RESTART;
    sigemptyset(&action.sa_mask);
    for (const int sig : {SIGTERM, SIGINT, SIGHUP}) {
        ::sigaction(sig, &action, nullptr);
        nightcap::darwin::chain_host_handler(sig);
    }
}

std::atomic<bool> g_restarting{false};

nightcap::Result<void> restart_self() {
    if (g_restarting.exchange(true)) return {};
    const nightcap::Result<void> started = spawn_with_cpus_before_limit(g_this_launch);
    if (!started) {
        std::fprintf(stderr, "[nightcap] cannot restart: %s\n", started.error().message.c_str());
        g_restarting = false;
        return started;
    }
    std::fputs("[nightcap] restarting\n", stderr);
    quit_app();
    return {};
}

nightcap::Result<nightcap::instance::InstanceDir> instance_dir_for(const nightcap::runtime::Paths& paths) {
    if (auto inherited = nightcap::instance::InstanceDir::from_environment()) return std::move(*inherited);
    auto dir = nightcap::instance::InstanceDir::for_this_install();
    if (dir) return dir;
    std::fprintf(stderr, "[nightcap] using the state folder for the instance lock: %s\n", dir.error().message.c_str());
    (void)nightcap::runtime::Paths::EnsureDirectory(paths.state_root());
    return nightcap::instance::InstanceDir::at(paths.state_root() / "instance");
}

bool keep_relaunch_link(const std::vector<std::string>& arguments) {
    for (std::size_t i = 0; i + 1 < arguments.size(); ++i) {
        if (arguments[i] == "-protocolString" && nightcap::instance::is_roblox_launch_link(arguments[i + 1])) {
            if (!std::exchange(g_relaunch_pending, true)) {
                std::fputs("[nightcap] the client restarts for a join link\n", stderr);
                open_after_exit(arguments[i + 1]);
            }
            return true;
        }
    }
    return false;
}

void describe(const char* label, std::uintptr_t address) {
    const auto info = g_linker->describe_address(address);
    if (!info) {
        // Host code: its file and offset, for addr2line on an unstripped build.
        Dl_info host{};
        if (dladdr(reinterpret_cast<void*>(address), &host) == 0 || host.dli_fname == nullptr) return;
        std::fprintf(stderr, "  %s 0x%lx  %s+0x%lx  %s\n", label, static_cast<unsigned long>(address), host.dli_fname,
                     static_cast<unsigned long>(address - reinterpret_cast<std::uintptr_t>(host.dli_fbase)),
                     host.dli_sname != nullptr ? host.dli_sname : "");
        return;
    }
    std::fprintf(stderr, "  %s 0x%lx  %s+0x%lx  %s\n", label, static_cast<unsigned long>(address),
                 info->library.c_str(), static_cast<unsigned long>(address - info->base), info->symbol.c_str());
}

// Diagnostic only: not async-signal-safe. A signal raised while it runs (a
// heap too broken to describe the stack) ends the report.
void report_crash(int sig, siginfo_t* info, void* context) {
    static std::atomic<bool> reporting{false};
    if (reporting.exchange(true)) return;
    if (nightcap::darwin::app_quit_asked()) nightcap::diagnostics::SupportWatch::ReportQuitting();
    nightcap::diagnostics::SupportWatch::ReportSignal(sig);
    const auto* regs = &static_cast<ucontext_t*>(context)->uc_mcontext;
    const auto rip = static_cast<std::uintptr_t>(regs->gregs[REG_RIP]);
    const auto rsp = static_cast<std::uintptr_t>(regs->gregs[REG_RSP]);
    std::fprintf(stderr, "nightcap: signal %d, fault address %p, rip 0x%lx\n", sig, info->si_addr,
                 static_cast<unsigned long>(rip));
    std::fflush(stderr);
    describe("rip", rip);
    auto frame = static_cast<std::uintptr_t>(regs->gregs[REG_RBP]);
    for (int i = 0; i < 32 && frame % 8 == 0 && frame >= rsp && frame - rsp < (8u << 20); ++i) {
        const auto* words = reinterpret_cast<const std::uintptr_t*>(frame);
        describe("frame", words[1]);
        frame = words[0];
    }
    for (int i = 0; i < 64; ++i) describe("stack", reinterpret_cast<const std::uintptr_t*>(rsp)[i]);
    std::fflush(stderr);
}

void on_crash(int sig, siginfo_t* info, void* context) {
    report_crash(sig, info, context);
    _exit(128 + sig);
}

// An abort, such as glibc's on a corrupt heap, is reported, then raised again
// so it still ends the process as an abort.
void on_abort(int sig, siginfo_t* info, void* context) {
    report_crash(sig, info, context);
    signal(sig, SIG_DFL);
    raise(sig);
}

void install_crash_report() {
    static char stack[64 * 1024];
    stack_t alt{};
    alt.ss_sp = stack;
    alt.ss_size = sizeof stack;
    sigaltstack(&alt, nullptr);
    struct sigaction action{};
    action.sa_sigaction = on_crash;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    for (int sig : {SIGSEGV, SIGBUS, SIGILL, SIGFPE}) sigaction(sig, &action, nullptr);
    struct sigaction aborted{};
    aborted.sa_sigaction = on_abort;
    aborted.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigaction(SIGABRT, &aborted, nullptr);
}

struct ExitReport {
    int status = 1;
    ~ExitReport() { nightcap::diagnostics::SupportWatch::ReportExit(status); }
};

bool g_support_watch = false;

void stop_play_clock();

void on_client_exit(int status) {
    nightcap::run::flush_cookie_storage();
    stop_play_clock();
    // A crash in the client's exit handlers comes after the player quit.
    if (g_support_watch) nightcap::diagnostics::SupportWatch::ReportQuitting();
    if (g_support_watch) nightcap::diagnostics::SupportWatch::ReportExit(status);
}

void report_launch_policy(const nightcap::runtime::LaunchPolicyReport& report) {
    for (const std::string& note : report.notes) std::fprintf(stderr, "[nightcap] launch: %s\n", note.c_str());
    for (const std::string& problem : report.problems)
        std::fprintf(stderr, "[nightcap] launch problem: %s\n", problem.c_str());
}

std::optional<nightcap::diagnostics::SupportWatch> start_support_watch(const nightcap::diagnostics::SessionLog& log,
                                                                       bool headless) {
    if (!log.active()) return std::nullopt;
    std::vector<std::string> environment;
    bool headless_set = false;
    for (char** entry = environ; entry != nullptr && *entry != nullptr; ++entry) {
        environment.emplace_back(*entry);
        headless_set = headless_set || environment.back().starts_with("NIGHTCAP_HEADLESS=");
    }
    // Headless from config.yaml alone: the watcher must not open a crash dialog.
    if (headless && !headless_set) environment.emplace_back("NIGHTCAP_HEADLESS=1");
    nightcap::Result<nightcap::diagnostics::SupportWatch> watch = nightcap::diagnostics::SupportWatch::Start(
        {self_program(), std::move(environment), log.path(), log.terminal_stderr()});
    if (!watch) {
        std::fprintf(stderr, "[nightcap] support bundle: %s\n", watch.error().message.c_str());
        return std::nullopt;
    }
    g_support_watch = true;
    nightcap::darwin::set_exit_observer(on_client_exit);
    return std::move(*watch);
}

struct Session {
    nightcap::instance::InstanceLock lock;
    // Keeps Settings from clearing the client's cache under it.
    nightcap::runtime::RobloxDataLock data_lock;
    nightcap::diagnostics::SessionLog log;
    nightcap::config::Settings settings;
    // What config.yaml itself said at launch, without the environment's overrides.
    nightcap::config::Settings file_settings;
    std::shared_ptr<nightcap::instance::Channel> channel;
    std::optional<nightcap::diagnostics::SupportWatch> support_watch;
    bool vr = false;
};

struct Performance {
    std::optional<nightcap::perf::GameModeSession> game_mode;
    std::unique_ptr<nightcap::perf::MemoryWatch> memory_limit;
};

// GameMode, the memory cap and MangoHud, before the client or Vulkan start.
// libgamemode keeps its D-Bus connection, so it is asked from the game's own process.
bool start_performance(const nightcap::config::Settings& settings, Performance& running) {
    const nightcap::config::PerformanceSettings& performance = settings.performance;
    unsigned cpu_threads = std::thread::hardware_concurrency();
    // First, so GameMode, core pinning and every thread the client starts stay inside the set.
    if (performance.cpu_cores > 0) {
        if (const auto limit = nightcap::perf::LimitProcessCpus(static_cast<int>(performance.cpu_cores)); limit) {
            g_cpus_before_limit = limit->from;
            g_cpus_limited.store(true, std::memory_order_release);
            nightcap::darwin::SetReportedCpuLimit(limit->count);
            cpu_threads = static_cast<unsigned>(limit->count);
            std::fprintf(stderr, "[nightcap] CPU cores: %d of %d (%s)\n", limit->count, limit->of,
                         nightcap::perf::CpuListText(limit->kept).c_str());
        } else {
            std::fprintf(stderr, "[nightcap] CPU cores: not limited: %s\n", limit.error().message.c_str());
        }
    }
    using Policy = nightcap::perf::GameModePolicy;
    const Policy policy = performance.gamemode == nightcap::config::GameMode::kOff ? Policy::kOff : Policy::kAuto;
    running.game_mode.emplace(nightcap::perf::GameModeSession::start(policy));
    using State = nightcap::perf::GameModeState;
    switch (running.game_mode->state()) {
    case State::kActive: std::fputs("[nightcap] GameMode: performance request active\n", stderr); break;
    case State::kAlreadyActive: std::fputs("[nightcap] GameMode: already active for this process\n", stderr); break;
    case State::kDeclinedCorePinning:
        if (running.game_mode->owns_request()) {
            std::fputs(
                "[nightcap] GameMode: changed which CPUs Nightcap runs on and could not be released. Set "
                "pin_cores=no in ~/.config/gamemode.ini to avoid the pinning\n",
                stderr);
            break;
        }
        std::fputs(
            "[nightcap] GameMode: released, since it changed which CPUs Nightcap runs on. Set pin_cores=no in "
            "~/.config/gamemode.ini to keep it\n",
            stderr);
        break;
    case State::kRequestFailed:
        std::fprintf(stderr, "[nightcap] GameMode: request failed: %s\n", running.game_mode->detail().c_str());
        break;
    default: break;
    }
    if (performance.memory_limit_mb > 0) {
        running.memory_limit = std::make_unique<nightcap::perf::MemoryWatch>();
        if (const auto started =
                running.memory_limit->start(static_cast<std::uint64_t>(performance.memory_limit_mb) << 20);
            !started) {
            std::fprintf(stderr, "nightcap: memory limit: %s\n", started.error().message.c_str());
            return false;
        }
        std::fprintf(stderr, "[nightcap] memory limit: RSS+swap watchdog at %lld MiB\n",
                     static_cast<long long>(performance.memory_limit_mb));
    }
    // MangoHud's Vulkan layer is implicit, enabled by this variable; OpenGL needs
    // its preload, which only a launch under `mangohud` gives.
    if (performance.mangohud) setenv("MANGOHUD", "1", 0);
    using Encode = nightcap::config::EncodeThread;
    const bool encode_thread =
        performance.encode_thread == Encode::kOn || (performance.encode_thread == Encode::kAuto && cpu_threads >= 4);
    nightcap::darwin::set_metal_encode_thread(encode_thread);
    std::fprintf(stderr, "[nightcap] Metal encode thread: %s (%u CPU threads)\n", encode_thread ? "on" : "off",
                 cpu_threads);
    return true;
}

nightcap::session::JoinLog g_join_log;

void note_opened_link(std::string_view origin) { g_join_log.NoteLink(origin, std::chrono::steady_clock::now()); }

struct GameWatch {
#ifdef NIGHTCAP_HAS_SERVER_INFO_OVERLAY
    std::unique_ptr<nightcap::session::ServerInfoOverlay> overlay;
#endif
#ifdef NIGHTCAP_HAS_DISCORD_RPC
    std::unique_ptr<nightcap::session::discord::Presence> discord;
    nightcap::session::discord::Launch launch;
#endif
    // The join request says how the client asked to get in; the join that follows names the server.
    nightcap::session::GameEvent request;
    nightcap::session::PastServer joined;
    std::filesystem::path history_file;
    std::size_t history_keep = 0;
    std::filesystem::path play_time_file;
    // Guards `joined`, `history_written`, `server_known` and `clock`, which the location lookup and the exit reach
    // from other threads.
    std::mutex history_lock;
    bool history_written = false;
    // The join's own server is known; until then a location found is the last server's.
    bool server_known = false;
    nightcap::session::PlayClock clock;
    std::atomic<bool> clock_running{false};
    nightcap::session::ClientLogTail tail;

    GameWatch() = default;
    GameWatch(const GameWatch&) = delete;
    GameWatch& operator=(const GameWatch&) = delete;
    ~GameWatch();

    void Remember(const nightcap::session::GameEvent& event);
    void OnRegion(const std::string& region);
    // Saves the time played so far, every PlayClock::kSaveEvery; called per client log line.
    void Tick();
    void StopClock();
    void SaveLap(const std::optional<nightcap::session::PlayClock::Lap>& lap);

    void On(const nightcap::session::GameEvent& event);
};

std::atomic<GameWatch*> g_game_watch{nullptr};

// Settings saved while the game runs, on the config thread; none of them touches a frame.
void apply_live_settings(const nightcap::config::Settings& before, const nightcap::config::Settings& after,
                         Performance& performance, GameWatch& watch) {
    if (after.input.controller_deadzone != before.input.controller_deadzone) {
        nightcap::darwin::set_stick_deadzone(after.input.controller_deadzone / 100.0);
        std::fprintf(stderr, "[gamepad] stick deadzone %d%%\n", after.input.controller_deadzone);
    }
    if (after.performance.memory_limit_mb != before.performance.memory_limit_mb) {
        if (performance.memory_limit) performance.memory_limit->stop();
        performance.memory_limit.reset();
        if (after.performance.memory_limit_mb > 0) {
            auto watch_memory = std::make_unique<nightcap::perf::MemoryWatch>();
            if (const auto started =
                    watch_memory->start(static_cast<std::uint64_t>(after.performance.memory_limit_mb) << 20);
                started) {
                performance.memory_limit = std::move(watch_memory);
                std::fprintf(stderr, "[nightcap] memory limit: %lld MiB\n",
                             static_cast<long long>(after.performance.memory_limit_mb));
            } else {
                std::fprintf(stderr, "[nightcap] memory limit: %s\n", started.error().message.c_str());
            }
        } else {
            std::fputs("[nightcap] memory limit: off\n", stderr);
        }
    }
    const nightcap::config::GraphicsSettings& graphics = after.graphics;
    // The upscaler and anti-aliasing in `after` are the launch's: they apply only then.
    if (nightcap::config::EffectiveSharpness(graphics) != nightcap::config::EffectiveSharpness(before.graphics)) {
        nightcap::darwin::set_metal_scene_sharpness(nightcap::config::EffectiveSharpness(graphics));
    }
#ifdef NIGHTCAP_HAS_VR
    const nightcap::config::VrSettings& vr = after.vr;
    if (vr.frame_rate_limit != before.vr.frame_rate_limit || vr.hand_pose != before.vr.hand_pose ||
        vr.hand_pitch != before.vr.hand_pitch || vr.world_scale != before.vr.world_scale) {
        nightcap::run::TuneVr(vr);
    }
#endif
    if (after.window.title != before.window.title) nightcap::darwin::appkit::set_game_title(after.window.title);
#ifdef NIGHTCAP_HAS_DISCORD_RPC
    if (watch.discord != nullptr && !nightcap::config::SameDiscordDisplay(after.discord_rpc, before.discord_rpc)) {
        watch.discord->update(after.discord_rpc);
    }
#else
    (void)watch;
#endif
}

GameWatch::~GameWatch() {
    g_game_watch = nullptr;
    tail.Stop();
#ifdef NIGHTCAP_HAS_SERVER_INFO_OVERLAY
    // Its lookup thread calls OnRegion, so it goes before the members that uses.
    overlay.reset();
#endif
    StopClock();
}

void stop_play_clock() {
    if (GameWatch* const watch = g_game_watch.load(); watch != nullptr) watch->StopClock();
}

void GameWatch::SaveLap(const std::optional<nightcap::session::PlayClock::Lap>& lap) {
    if (!lap || play_time_file.empty()) return;
    const std::int64_t now =
        std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    const nightcap::Result<void> added =
        nightcap::session::AddPlayTime(play_time_file, lap->place_id, lap->seconds, now);
    if (!added) std::fprintf(stderr, "[nightcap] play time: %s\n", added.error().message.c_str());
}

void GameWatch::Tick() {
    if (!clock_running.load(std::memory_order_relaxed)) return;
    const std::lock_guard guard(history_lock);
    SaveLap(clock.Due(std::chrono::steady_clock::now()));
}

void GameWatch::StopClock() {
    const std::lock_guard guard(history_lock);
    SaveLap(clock.Stop(std::chrono::steady_clock::now()));
    clock_running = false;
}

void GameWatch::OnRegion(const std::string& region) {
    const std::lock_guard guard(history_lock);
    if (!server_known) return;
    joined.region = region;
    if (!history_written) return;
    const nightcap::Result<void> written =
        nightcap::session::UpdateServerHistory(history_file, [&](nightcap::session::ServerList& list) {
            for (nightcap::session::PastServer& server : list) {
                if (server.place_id == joined.place_id && server.job_id == joined.job_id) server.region = region;
            }
        });
    if (!written) std::fprintf(stderr, "[nightcap] server history: %s\n", written.error().message.c_str());
}

const char* event_name(nightcap::session::GameEvent::Kind kind) {
    using Kind = nightcap::session::GameEvent::Kind;
    switch (kind) {
    case Kind::kJoinRequest: return "join request";
    case Kind::kJoining: return "joining";
    case Kind::kServer: return "server";
    case Kind::kPlaying: return "playing";
    case Kind::kLeft: return "left";
    case Kind::kJoinFailed: return "join failed";
    }
    return "?";
}

void GameWatch::On(const nightcap::session::GameEvent& event) {
    std::string detail;
    if (event.place_id != 0) detail += " place " + std::to_string(event.place_id);
    if (!event.address.empty()) {
        detail += " " + nightcap::session::RedactAddress(event.address) +
                  (event.port != 0 ? ":" + std::to_string(event.port) : "");
    }
    std::fprintf(stderr, "[nightcap] game %s%s\n", event_name(event.kind), detail.c_str());
    if (const std::optional<std::string> join = g_join_log.On(event, std::chrono::steady_clock::now())) {
        std::fprintf(stderr, "%s\n", join->c_str());
    }
    using Kind = nightcap::session::GameEvent::Kind;
    if (event.kind == Kind::kJoinFailed) {
        std::optional<std::string> fallback;
        {
            const std::lock_guard guard(history_lock);
            fallback = nightcap::session::PlaceLinkAfterFailedJoin(request);
        }
        if (fallback) {
            std::fputs("[nightcap] that server is gone, so Nightcap joins the game on another server\n", stderr);
            nightcap::darwin::open_link_in_app(std::move(*fallback), "fallback");
        }
    }
    if (event.kind == Kind::kJoining || event.kind == Kind::kLeft) {
        nightcap::darwin::appkit::set_game_session_active(event.kind == Kind::kJoining);
        // glibc keeps what the last game freed in its arenas until trimmed.
        malloc_trim(0);
    }
    if (event.kind == Kind::kPlaying) {
        // Frame reports then cover play alone, not the load into the game.
        nightcap::metal::RestartFrameReport();
        nightcap::graphics::pacing::RestartWindow();
    }
    Remember(event);
#ifdef NIGHTCAP_HAS_SERVER_INFO_OVERLAY
    if (overlay != nullptr) overlay->OnGameEvent(event);
#endif
#ifdef NIGHTCAP_HAS_DISCORD_RPC
    if (discord == nullptr) return;
    using Phase = nightcap::session::discord::Phase;
    switch (event.kind) {
    case Kind::kJoining:
        launch = {};
        launch.place_id = joined.place_id;
        launch.server_id = joined.job_id;
        launch.private_server = !joined.public_server;
        discord->set(Phase::kJoining, &launch);
        break;
    case Kind::kPlaying: discord->set(Phase::kPlaying, &launch); break;
    case Kind::kLeft: discord->set(Phase::kBrowsing, nullptr); break;
    case Kind::kJoinRequest:
    case Kind::kServer:
    case Kind::kJoinFailed: break;
    }
#endif
}

void GameWatch::Remember(const nightcap::session::GameEvent& event) {
    using Kind = nightcap::session::GameEvent::Kind;
    const std::lock_guard guard(history_lock);
    const auto now = std::chrono::steady_clock::now();
    switch (event.kind) {
    case Kind::kJoinRequest: request = event; return;
    case Kind::kJoining:
        // A teleport starts a join without leaving first.
        SaveLap(clock.Stop(now));
        clock_running = false;
        history_written = false;
        server_known = false;
        joined = {
            .place_id = event.place_id,
            .job_id = event.job_id,
            .public_server = request.public_server,
            .join_type = request.join_type,
            .access_code = request.access_code,
            .link_code = request.link_code};
        request = {};
        return;
    case Kind::kServer: server_known = true; return;
    case Kind::kPlaying: break;
    // A failed or ended join's codes must not reach the next join, which may log no request of its own.
    // A failed join leaves the player where they were, so only leaving stops the clock.
    case Kind::kJoinFailed: request = {}; return;
    case Kind::kLeft:
        request = {};
        SaveLap(clock.Stop(now));
        clock_running = false;
        return;
    default: return;
    }
    if (!play_time_file.empty()) {
        SaveLap(clock.Start(joined.place_id, now));
        clock_running = clock.running();
    }
    if (history_file.empty() || history_keep == 0 || joined.place_id <= 0) return;
    history_written = true;
    nightcap::session::PastServer server = joined;
    server.last_played =
        std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    const nightcap::Result<void> saved = nightcap::session::UpdateServerHistory(
        history_file, [&](nightcap::session::ServerList& list) { AddServer(list, server, history_keep); });
    if (!saved) std::fprintf(stderr, "[nightcap] server history: %s\n", saved.error().message.c_str());
}

std::filesystem::path fleasion_bundle(const nightcap::runtime::Paths& paths);
std::filesystem::path client_bundle(const nightcap::runtime::Paths& paths);

// The CA file Roblox reads in place of its own; Nightcap's lookups trust the same.
std::optional<std::filesystem::path> roblox_ca_bundle(const nightcap::config::Settings& settings,
                                                      const nightcap::runtime::Paths& paths) {
    if (settings.fleasion.enabled) return fleasion_bundle(paths);
    if (settings.network.ca_bundle) return client_bundle(paths);
    return std::nullopt;
}

#ifdef NIGHTCAP_HAS_ONLINE_LOOKUPS
nightcap::network::HttpOptions http_options(const nightcap::config::Settings& settings,
                                            const nightcap::runtime::Paths& paths) {
    nightcap::network::HttpOptions options;
    options.proxy = nightcap::config::EffectiveProxy(settings);
    options.ca_bundle = roblox_ca_bundle(settings, paths);
    return options;
}
#endif

void watch_game(const nightcap::config::Settings& settings, const nightcap::runtime::Paths& paths,
                const std::filesystem::path& bundle, bool headless, GameWatch& watch) {
#ifdef NIGHTCAP_HAS_SERVER_INFO_OVERLAY
    if (!headless) {
        nightcap::session::OverlayOptions options;
        options.settings = settings.overlay;
        options.config_file = paths.config_file();
        options.font_folder = bundle / "Contents/Resources/content/fonts";
        options.geo_cache_file = paths.cache_root() / "geo.json";
#ifdef NIGHTCAP_HAS_ONLINE_LOOKUPS
        auto http = std::make_shared<nightcap::network::HttpClient>(http_options(settings, paths));
        options.fetch = [http](const std::string& url,
                               const std::atomic<bool>& cancel) -> nightcap::Result<std::string> {
            nightcap::network::HttpResult got = http->Get(url, &cancel);
            if (!got) return nightcap::fail(nightcap::network::DescribeHttpError(got.error()));
            return std::move(got->body);
        };
#endif
        options.install_datagram_hook = [](nightcap::session::DatagramHook hook) {
            nightcap::darwin::set_datagram_observer(hook);
        };
        options.install_quic_hook = [](nightcap::session::QuicRttHook hook) {
            nightcap::run::set_quic_rtt_observer(hook);
        };
        options.on_place = [&watch](const std::string& place) { watch.OnRegion(place); };
        watch.overlay = std::make_unique<nightcap::session::ServerInfoOverlay>(std::move(options));
        watch.overlay->Start();
    }
#else
    (void)bundle;
    (void)headless;
#endif
    watch.history_file = nightcap::session::ServerHistoryFile(paths.state_root());
    watch.history_keep = static_cast<std::size_t>(settings.launcher.server_history);
    if (settings.launcher.play_time && settings.launcher.server_history > 0)
        watch.play_time_file = nightcap::session::PlayTimeFile(paths.state_root());
    g_game_watch = &watch;
    std::string error;
#ifdef NIGHTCAP_HAS_DISCORD_RPC
    if (settings.discord_rpc.enabled) {
        nightcap::session::discord::PresenceOptions options;
        options.settings = settings.discord_rpc;
        options.http = http_options(settings, paths);
        auto started = nightcap::session::discord::Presence::start(std::move(options));
        if (started) {
            watch.discord = std::move(*started);
        } else {
            std::fprintf(stderr, "[nightcap] Discord off: %s\n", started.error().message.c_str());
        }
    }
#endif
    const bool started = watch.tail.Start(
        paths.home() / "Library/Logs/Roblox",
        [&watch](std::string_view line) {
            watch.Tick();
            if (const std::optional<nightcap::session::GameEvent> event = nightcap::session::ParseGameEvent(line)) {
                watch.On(*event);
                return;
            }
#ifdef NIGHTCAP_HAS_DISCORD_RPC
            if (watch.discord == nullptr) return;
            if (const std::optional<nightcap::session::GameStatus> status = nightcap::session::ParseGameStatus(line)) {
                watch.discord->apply(*status);
            }
#endif
        },
        &error);
    if (!started) std::fprintf(stderr, "nightcap: %s\n", error.c_str());
}

// Replaces this process with the Settings window. Returns only on failure.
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

// Unset when the window can't be shown; an unreadable config leaves the problem for the game to report.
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

// A plain start from the app menu opens the launcher unless launcher.open_game_directly is on.
bool opens_launcher(const nightcap::runtime::CommandLineOptions& command,
                    const nightcap::runtime::Environment& environment, const nightcap::runtime::Paths& paths) {
    if (!nightcap::runtime::StartsInLauncher(command)) return false;
    const std::optional<nightcap::config::Settings> settings = launcher_settings(environment, paths);
    return settings && !settings->launcher.open_game_directly;
}

bool game_running(const nightcap::runtime::Paths& paths) {
    const auto dir = instance_dir_for(paths);
    if (!dir) return false;
    const nightcap::Result<bool> held = nightcap::instance::lock_held(dir->lock_path());
    return held && *held;
}

std::filesystem::path fleasion_bundle(const nightcap::runtime::Paths& paths) {
    return paths.cache_root() / "fleasion/cacert.pem";
}

std::filesystem::path client_bundle(const nightcap::runtime::Paths& paths) {
    return paths.cache_root() / "ca-bundle/cacert.pem";
}

// The CA files Roblox and Nightcap's lookups trust. Returns false when the
// launch must stop.
bool prepare_trust(const nightcap::runtime::Environment& environment, const nightcap::runtime::Paths& paths,
                   nightcap::config::Settings& settings) {
    const std::filesystem::path system = nightcap::network::system_ca_bundle(environment);
    // Roblox reads only the bundle in its app; a bad file there fails every request.
    if (settings.network.ca_bundle) {
        const auto trust =
            nightcap::network::build_client_bundle(*settings.network.ca_bundle, system, client_bundle(paths));
        if (!trust) {
            const std::string error = trust.error().message + "; fix or clear Network > Certificates in Settings";
            std::fprintf(stderr, "nightcap: %s\n", error.c_str());
            (void)nightcap::desktop::ShowFailureDialog(environment, error);
            return false;
        }
        if (system.empty()) {
            std::fprintf(stderr, "[network] no system CA bundle found; Roblox trusts only %s\n",
                         settings.network.ca_bundle->c_str());
        } else {
            std::fprintf(stderr, "[network] Roblox trusts %s and %d more from %s\n", system.c_str(), *trust,
                         settings.network.ca_bundle->c_str());
        }
    }
    // Fleasion intercepts TLS, so the client must trust its CA or every request fails.
    if (settings.fleasion.enabled) {
        const std::filesystem::path base = settings.network.ca_bundle ? client_bundle(paths) : system;
        const auto trust = nightcap::network::build_fleasion_bundle(
            settings.fleasion.ca_certificate.value_or(
                nightcap::network::fleasion_certificate_path(environment, paths.home())),
            base, fleasion_bundle(paths), std::time(nullptr));
        if (!trust) {
            std::fprintf(stderr, "nightcap: %s; starting without Fleasion\n", trust.error().message.c_str());
            settings.fleasion.enabled = false;
        }
    }
    return true;
}

// Config, instance lock, network setup and session log, in that order, so a
// second launch hands its link over without touching files the running one
// uses, and leaves no log behind. Returns nothing when the launch must stop.
std::optional<Session> start_session(const nightcap::runtime::Environment& environment,
                                     const nightcap::runtime::Paths& paths, bool* headless, const std::string& link,
                                     bool* forwarded) {
    const nightcap::config::BootstrapResult bootstrapped =
        nightcap::config::EnsureConfigFile(paths.config_file(), paths.config_file_0x());
    if (!bootstrapped) {
        std::fprintf(stderr, "nightcap: %s: %s\n", paths.config_file().c_str(), bootstrapped.error.c_str());
        return std::nullopt;
    }
    nightcap::session::LaunchConfig launch = nightcap::session::LoadAtLaunch(environment, paths.config_file());
    const nightcap::config::LoadResult& config = launch.loaded;
    if (!config) {
        std::fprintf(stderr, "nightcap: %s: %s\n", paths.config_file().c_str(), config.error.c_str());
        return std::nullopt;
    }
    nightcap::config::Settings settings = config.settings;

    // The updater's test launch runs beside the user's session, on its own lock.
    (void)nightcap::runtime::Paths::EnsureDirectory(paths.state_root());
    const bool canary = nightcap::runtime::enabled(environment, "NIGHTCAP_ISOLATED_CANARY");
    const auto dir =
        canary ? nightcap::instance::InstanceDir::at(paths.state_root() / "canary") : instance_dir_for(paths);
    if (!dir) {
        std::fprintf(stderr, "nightcap: %s\n", dir.error().message.c_str());
        return std::nullopt;
    }
    auto lock = nightcap::instance::InstanceLock::acquire(dir->lock_path());
    if (!lock) {
        std::fprintf(stderr, "nightcap: %s\n", lock.error().message.c_str());
        return std::nullopt;
    }
    if (!lock->owned() && !link.empty() && !canary) {
        const nightcap::Result<void> sent = nightcap::instance::send_link(*dir, link);
        if (!sent) {
            std::fprintf(stderr, "nightcap: could not hand the link to the running Nightcap: %s\n",
                         sent.error().message.c_str());
            return std::nullopt;
        }
        std::fputs("nightcap: handed the link to the running Nightcap\n", stderr);
        *forwarded = true;
        return std::nullopt;
    }
    if (!lock->owned()) {
        std::fputs("nightcap: Nightcap is already running\n", stderr);
        return std::nullopt;
    }

    // With nothing on Fleasion's port its proxy would fail every request,
    // the update included, so this launch goes without it.
    if (settings.fleasion.enabled &&
        settings.fleasion.proxy_mode == nightcap::config::FleasionProxyMode::kEnvironment &&
        !nightcap::network::accepts_connections(settings.fleasion.proxy_port, std::chrono::milliseconds(250))) {
        std::fprintf(stderr, "nightcap: nothing is listening on Fleasion's proxy port %d; starting without Fleasion\n",
                     settings.fleasion.proxy_port);
        settings.fleasion.enabled = false;
    }
    if (!prepare_trust(environment, paths, settings)) return std::nullopt;
#ifdef NIGHTCAP_HAS_NETWORK_GIO
    if (settings.network.use_system_proxy && !nightcap::config::EffectiveProxy(settings)) {
        const auto system = nightcap::network::resolve_system_proxy();
        if (!system) {
            std::fprintf(stderr, "[nightcap] system proxy: %s; connecting directly\n", system.error().message.c_str());
        } else if (const auto& proxy = *system) {
            settings.network.proxy_host = proxy->host;
            settings.network.proxy_port = std::to_string(proxy->port);
            settings.network.proxy_scheme = std::string(nightcap::network::scheme_name(proxy->scheme));
            settings.network.use_system_proxy = false;
            std::fprintf(stderr, "[nightcap] system proxy: %s\n", nightcap::network::proxy_url(*proxy).c_str());
        }
    }
#endif
    std::string error;
    if (!nightcap::config::ExportEnvironment(settings, &error)) {
        std::fprintf(stderr, "nightcap: %s\n", error.c_str());
        return std::nullopt;
    }
    nightcap::graphics::SetPresentModePolicy(
        nightcap::graphics::ResolvePresentModePolicy(settings.graphics.present_mode, settings.graphics.vsync));
    *headless = *headless || settings.runtime.headless;
    nightcap::run::choose_renderer(environment, settings.graphics.renderer);
    setenv(nightcap::instance::kInstanceDirVariable, dir->path().c_str(), 1);

    std::shared_ptr<nightcap::instance::Channel> channel;
    if (!canary) {
        nightcap::instance::ChannelOptions channel_options;
        channel_options.on_quit = quit_app;
        channel_options.on_restart = restart_self;
        auto started = nightcap::instance::Channel::start(
            *dir, std::move(channel_options), link.empty() ? std::nullopt : std::optional<std::string>(link));
        if (started) {
            channel = std::move(*started);
            g_channel = channel;
        } else {
            std::fprintf(stderr, "[nightcap] links opened later will not reach this session: %s\n",
                         started.error().message.c_str());
        }
    }
    if (!channel && !link.empty()) g_unbrokered_links.push_back(link);

    const std::filesystem::path data_lock_path = nightcap::runtime::RobloxDataLockPath(paths);
    auto data_lock = nightcap::runtime::AcquireRobloxDataLock(data_lock_path, std::chrono::milliseconds(0));
    if (data_lock && !data_lock->has_value()) {
        std::fputs("[nightcap] waiting for the Roblox cache clear to finish\n", stderr);
        data_lock = nightcap::runtime::AcquireRobloxDataLock(data_lock_path, std::chrono::seconds(30));
    }
    if (!data_lock || !data_lock->has_value()) {
        std::fprintf(stderr, "nightcap: Roblox data is in use%s\n",
                     data_lock ? " by another Nightcap or a cache clear" : (": " + data_lock.error().message).c_str());
        (void)nightcap::desktop::ShowFailureDialog(environment,
                                                   "Nightcap could not start because another Nightcap is using its "
                                                   "Roblox data, or its cache is being cleared.");
        return std::nullopt;
    }

    const bool opengl_by_flag = !*headless && nightcap::run::follow_opengl_flag(environment, paths);
    auto log = nightcap::diagnostics::SessionLog::Start(environment, paths, {self_program()});
    if (opengl_by_flag) std::fputs("[nightcap] FFlagDebugGraphicsPreferOpenGL is on: drawing with OpenGL\n", stderr);
    if (log) {
        const char* graphics = *headless ? "headless" : nightcap::darwin::metal_offered() ? "metal" : "opengl";
        std::fputs(log.Header(environment, paths, graphics).c_str(), stdout);
        std::fflush(stdout);
    } else if (log.attempted()) {
        std::fprintf(stderr, "[nightcap] no session log: %s\n", log.error().c_str());
    }
    if (!bootstrapped.warning.empty()) std::fprintf(stderr, "[nightcap] config: %s\n", bootstrapped.warning.c_str());
    if (bootstrapped.imported) {
        std::fprintf(stderr, "[nightcap] config: copied %s to %s\n", paths.config_file_0x().c_str(),
                     paths.config_file().c_str());
    }
    for (const nightcap::config::IgnoredKey& ignored : config.ignored) {
        std::fprintf(stderr, "[nightcap] config: %s%s\n", ignored.reason.c_str(),
                     ignored.retired ? "; the next Settings save removes it" : "");
    }
    return Session{
        std::move(*lock),
        std::move(**data_lock),
        std::move(log),
        std::move(settings),
        std::move(launch.file),
        std::move(channel),
        {}};
}

constexpr unsigned char kArrowStandIn[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00,
    0x00, 0x40, 0x00, 0x00, 0x00, 0x40, 0x08, 0x06, 0x00, 0x00, 0x00, 0xaa, 0x69, 0x71, 0xde, 0x00, 0x00, 0x00,
    0x31, 0x49, 0x44, 0x41, 0x54, 0x78, 0xda, 0xed, 0xc6, 0xc1, 0x09, 0x00, 0x40, 0x08, 0x04, 0xb1, 0xd5, 0xeb,
    0xbf, 0xe7, 0xf3, 0x61, 0x13, 0x42, 0x02, 0x03, 0x93, 0x24, 0x35, 0xf5, 0xf4, 0xf6, 0x01, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x5b, 0x3e, 0x01, 0xd6, 0x00, 0x08,
    0xe1, 0xf4, 0x7e, 0x7b, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82};
constexpr unsigned char kTextStandIn[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52, 0x00,
    0x00, 0x00, 0x20, 0x00, 0x00, 0x00, 0x40, 0x08, 0x06, 0x00, 0x00, 0x00, 0x7b, 0x8e, 0x75, 0xae, 0x00,
    0x00, 0x00, 0x28, 0x49, 0x44, 0x41, 0x54, 0x78, 0xda, 0xed, 0xc5, 0xc1, 0x0d, 0x00, 0x30, 0x08, 0xc4,
    0xb0, 0x83, 0xee, 0xbf, 0x73, 0x79, 0xb0, 0x05, 0xb6, 0x14, 0x25, 0x49, 0x6a, 0xea, 0xe9, 0xed, 0x01,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x5b, 0x3e, 0x21, 0xf7, 0x00, 0x09, 0x3b, 0x16, 0xee, 0xed,
    0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82};

bool use_system_cursors(const nightcap::runtime::Paths& paths, const std::filesystem::path& bundle,
                        std::string* error) {
    const std::filesystem::path folder = paths.cache_root() / "cursors";
    std::error_code made;
    std::filesystem::create_directories(folder, made);
    if (made) return *error = folder.string() + ": " + made.message(), false;
    const auto write = [&](const char* name, std::string_view bytes) -> std::filesystem::path {
        const std::filesystem::path file = folder / name;
        const nightcap::Result<std::filesystem::path> temporary = nightcap::runtime::WritePrivateTemporary(file, bytes);
        if (!temporary) return *error = temporary.error().message, std::filesystem::path{};
        std::error_code renamed;
        std::filesystem::rename(*temporary, file, renamed);
        if (renamed) return *error = file.string() + ": " + renamed.message(), std::filesystem::path{};
        return file;
    };
    const std::filesystem::path arrow =
        write("arrow.png", {reinterpret_cast<const char*>(kArrowStandIn), sizeof kArrowStandIn});
    const std::filesystem::path text =
        write("text.png", {reinterpret_cast<const char*>(kTextStandIn), sizeof kTextStandIn});
    if (arrow.empty() || text.empty()) return false;
    const std::filesystem::path resources = bundle / "Contents/Resources";
    for (const char* root : {"content/textures", "ExtraContent/textures", "PlatformContent/pc/textures"}) {
        for (const char* folder_name : {"", "Cursors/KeyboardMouse/"}) {
            const std::filesystem::path stock = resources / root / folder_name;
            nightcap::darwin::overlay_file(stock / "ArrowCursor.png", arrow);
            nightcap::darwin::overlay_file(stock / "ArrowFarCursor.png", arrow);
            nightcap::darwin::overlay_file(stock / "IBeamCursor.png", text);
        }
    }
    return true;
}

bool desktop_prefers_dark() {
#ifdef NIGHTCAP_HAS_DESKTOP_GIO
    return nightcap::desktop::ReadDesktopColorScheme() == nightcap::desktop::ColorScheme::kDark;
#else
    return false;
#endif
}

std::optional<nightcap::runtime::GameTheme> theme_setting(nightcap::config::Theme theme) {
    using nightcap::runtime::GameTheme;
    switch (theme) {
    case nightcap::config::Theme::kLight: return GameTheme::kLight;
    case nightcap::config::Theme::kDark: return GameTheme::kDark;
    case nightcap::config::Theme::kSystem: return GameTheme::kSystem;
    case nightcap::config::Theme::kRoblox: break;
    }
    return std::nullopt;
}

bool save_setting(const nightcap::runtime::Paths& paths, std::string_view key, std::string value) {
    const nightcap::config::ConfigText read = nightcap::config::ReadConfigText(paths.config_file());
    const nightcap::config::Edit edit{std::string(key), std::move(value)};
    const nightcap::config::TextEdit edited =
        read ? nightcap::config::SaveConfigEdits(paths.config_file(), read.text, std::span(&edit, 1))
             : nightcap::config::TextEdit{{}, read.error};
    if (!edited) std::fprintf(stderr, "[nightcap] %s: %s\n", std::string(key).c_str(), edited.error.c_str());
    return static_cast<bool>(edited);
}

void sync_theme(const nightcap::runtime::Paths& paths, nightcap::config::Theme setting) {
    using nightcap::runtime::GameTheme;
    const bool desktop_dark = desktop_prefers_dark();
    const std::filesystem::path storage = nightcap::runtime::RobloxDataRoot(paths) / "LocalStorage/appStorage.json";
    const std::filesystem::path synced = paths.state_root() / "theme-sync";
    const std::optional<nightcap::runtime::ThemeSyncPlan> plan = nightcap::runtime::PlanThemeSync(
        theme_setting(setting), nightcap::runtime::ReadGameTheme(storage), nightcap::runtime::ReadSyncedTheme(synced));
    const GameTheme theme = plan ? plan->theme : GameTheme::kSystem;
    bool saved = plan.has_value();
    if (plan && plan->write_game) {
        const nightcap::Result<void> written = nightcap::runtime::WriteGameTheme(storage, theme, desktop_dark);
        if (!written) std::fprintf(stderr, "[nightcap] theme: %s\n", written.error().message.c_str());
        saved = saved && written.has_value();
    }
    if (plan && plan->write_setting) {
        saved = save_setting(paths, "appearance.theme", std::string(nightcap::runtime::GameThemeName(theme))) && saved;
    }
    if (saved) (void)nightcap::runtime::WriteSyncedTheme(synced, theme);
    const bool dark = theme == GameTheme::kDark || (theme == GameTheme::kSystem && desktop_dark);
    nightcap::darwin::set_appearance(dark ? nightcap::darwin::appkit::Appearance::kDark
                                          : nightcap::darwin::appkit::Appearance::kLight);
    std::fprintf(stderr, "[nightcap] theme: %s, %s\n", std::string(nightcap::runtime::GameThemeName(theme)).c_str(),
                 dark ? "dark" : "light");
}

// Desktops that read mimeinfo.cache learn of a new link handler from it. Run
// from the host's own folders: the AppImage's copy of PATH leads into it.
void refresh_app_cache(const std::filesystem::path& applications) {
    for (const char* dir : {"/usr/local/bin", "/usr/bin", "/bin"}) {
        const std::filesystem::path program = std::filesystem::path(dir) / "update-desktop-database";
        if (::access(program.c_str(), X_OK) != 0) continue;
        const nightcap::Result<void> started = nightcap::instance::spawn_detached(
            {program, {program.string(), "-q", applications.string()}, {"PATH=/usr/local/bin:/usr/bin:/bin"}, {}});
        if (!started) std::fprintf(stderr, "[appimage] %s\n", started.error().message.c_str());
        return;
    }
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
    const auto done =
        desktop::set_up_desktop(places, appimage, desktop::appimage_icon(environment),
                                {.app_menu = command.add_to_app_menu, .roblox_links = command.open_roblox_links},
                                [&] { return save_setting(paths, "runtime.app_menu_entry", "true"); });
    if (!done) {
        std::fprintf(stderr, "nightcap: %s\n", done.error().message.c_str());
        return 1;
    }
    for (const std::string& warning : done->warnings) std::fprintf(stderr, "nightcap: %s\n", warning.c_str());
    if (done->change != desktop::AppMenuChange::kNone) refresh_app_cache(places.entry.parent_path());
    if (command.add_to_app_menu) std::puts("Nightcap is in the app menu");
    if (command.open_roblox_links) std::puts("Roblox links from the website open Nightcap");
    return 0;
}

// An AppImage asks once to join the app menu, then keeps its entry in step
// with runtime.app_menu_entry and with where the AppImage now is.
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
                                   "in Settings > System.",
                                   {"Not Now", "Add"})
                    : std::nullopt;
        // An "Add" that could not be saved asks again next time.
        if (answer && *answer == 1 && save_setting(paths, "runtime.app_menu_entry", "true")) {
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
    if (updated->change != desktop::AppMenuChange::kNone) refresh_app_cache(places.entry.parent_path());
    switch (updated->change) {
    case desktop::AppMenuChange::kAdded: std::fprintf(stderr, "[appimage] added to the app menu\n"); break;
    case desktop::AppMenuChange::kUpdated:
        std::fprintf(stderr, "[appimage] app menu entry now opens %s\n", appimage.c_str());
        break;
    case desktop::AppMenuChange::kRemoved: std::fprintf(stderr, "[appimage] removed the app menu entry\n"); break;
    case desktop::AppMenuChange::kNone: break;
    }
}

// The client reads its FFlags and assets from its bundle; Nightcap's are laid
// over them there, so the installed client stays as the updater left it.
bool prepare_client_files(const nightcap::runtime::Environment& environment, const nightcap::runtime::Paths& paths,
                          const Session& session, const std::filesystem::path& bundle) {
    const nightcap::config::Settings& settings = session.settings;
    const std::filesystem::path fflags = paths.config_root() / "fflags.json";
    const nightcap::config::ClientSettingsJson built = nightcap::config::BuildClientSettings(fflags);
    std::string error = built.error;
    std::string json =
        nightcap::run::AddMsaaFlags(nightcap::run::AddThumbnailFlags(nightcap::run::AddUpdatePromptFlags(built.json)));
#ifdef NIGHTCAP_HAS_VR
    if (session.vr) {
        json = nightcap::run::AddVrFlags(json, settings.vr.spatial_toolbar);
        nightcap::run::UseVrHome(bundle);
    }
#endif
    sync_theme(paths, settings.appearance.theme);
    const std::filesystem::path file = paths.state_root() / "ClientAppSettings.json";
    if (built && !nightcap::config::WriteClientSettingsFile(file, json, &error)) error = "FFlags: " + error;
    if (!error.empty()) {
        std::fprintf(stderr, "nightcap: %s\n", error.c_str());
        (void)nightcap::desktop::ShowFailureDialog(environment, "Nightcap could not apply your FFlags.\n\n" + error);
        return false;
    }
    nightcap::darwin::overlay_file(bundle / "Contents/MacOS/ClientSettings/ClientAppSettings.json", file);
    if (nightcap::run::fflags_trace_enabled(environment)) nightcap::run::report_submitted_flags(json);
    if (const auto ca_bundle = roblox_ca_bundle(settings, paths)) {
        nightcap::darwin::overlay_file(bundle / "Contents/Resources/ssl/cacert.pem", *ca_bundle);
    }
    if (settings.fleasion.enabled) {
        if (settings.fleasion.clear_cache_on_launch) {
            const auto cleared =
                nightcap::runtime::ClearRobloxCache(session.data_lock, nightcap::runtime::RobloxDataRoot(paths));
            if (!cleared)
                std::fprintf(stderr, "[nightcap] Fleasion cache clear: %s\n", cleared.error().message.c_str());
        }
    }
    if (built.from_file > 0) std::fprintf(stderr, "[nightcap] %zu FFlags from %s\n", built.from_file, fflags.c_str());

    if (const std::optional<int> cap =
            nightcap::perf::saved_settings_cap(nightcap::config::ToFrameRate(settings.graphics.frame_rate_limit))) {
        if (const auto written =
                nightcap::perf::write_saved_settings_cap(nightcap::runtime::RobloxDataRoot(paths), *cap);
            !written) {
            std::fprintf(stderr, "[nightcap] frame-rate cap: %s\n", written.error().message.c_str());
        } else if (nightcap::run::fflags_trace_enabled(environment)) {
            std::fprintf(stderr, "[nightcap] frame-rate cap: %d FPS in Mac client settings\n", *cap);
        }
    }
    const nightcap::runtime::TextRead saved_settings = nightcap::runtime::ReadTextFile(
        nightcap::runtime::RobloxDataRoot(paths) / "GlobalBasicSettings_13.xml", true, 1 << 20);
    if (saved_settings && !saved_settings.missing) {
        const std::string quality = nightcap::perf::DescribeSavedGraphics(
            nightcap::perf::ParseSavedGraphics(saved_settings.text),
            nightcap::perf::FlagNumber(json, nightcap::perf::kQualityOverrideFlag));
        std::fprintf(stderr, "%s\n", quality.c_str());
    }
    if (settings.assets.overlay) {
        nightcap::darwin::overlay_directory(bundle / "Contents/Resources", paths.asset_overlay_dir());
    }
    const auto font = nightcap::graphics::PrepareCustomFontOverlay(
        paths.custom_font_dir(), bundle / "Contents/Resources/content/fonts", paths.custom_font_overlay_dir());
    if (!font) {
        std::fprintf(stderr, "[nightcap] custom font: %s\n", font.error().message.c_str());
    } else if (const std::optional<nightcap::graphics::CustomFontOverlay>& overlay = *font) {
        nightcap::darwin::overlay_directory(bundle / "Contents/Resources", overlay->root);
        std::fprintf(stderr, "[nightcap] custom font: %zu fonts and %zu families use it\n", overlay->fonts_linked,
                     overlay->families_rewritten);
    }
    const std::vector<nightcap::settings::ReplacementOverlay> replaced =
        nightcap::settings::HoldReplacementOverlays(nightcap::settings::PlanReplacementOverlays(
            paths.replacements_dir(), bundle / "Contents/Resources", settings.input.system_cursor));
    for (const auto& [guest, host] : replaced) nightcap::darwin::overlay_file(guest, host);
    if (!replaced.empty()) std::fprintf(stderr, "[nightcap] your cursors and sounds: %zu files\n", replaced.size());
    if (settings.input.system_cursor && !use_system_cursors(paths, bundle, &error)) {
        std::fprintf(stderr, "[nightcap] system cursor: %s\n", error.c_str());
    }
#ifdef NIGHTCAP_HAS_TEXTURE_OVERRIDES
    const std::optional<std::string> dump = environment.Get("NIGHTCAP_TEXTURE_DUMP_DIR");
    auto overrides = std::make_shared<nightcap::graphics::TextureOverrides>(
        settings.assets.texture_overrides ? paths.texture_override_dir().string() : std::string(),
        dump.value_or(std::string()));
    if (overrides->enabled()) {
        if (overrides->overriding()) {
            std::fprintf(stderr, "[nightcap] texture overrides from %s\n", paths.texture_override_dir().c_str());
        }
        if (overrides->dumping()) std::fprintf(stderr, "[nightcap] dumping textures to %s\n", dump->c_str());
        nightcap::darwin::set_texture_overrides(std::move(overrides));
    }
#endif
    return true;
}

#ifdef NIGHTCAP_HAS_UPDATER
// The installed client's executable, after updating it here when `update` asks for that. Empty when the
// launch must stop.
std::filesystem::path installed_client(const nightcap::runtime::Environment& environment,
                                       const nightcap::runtime::Paths& paths, bool update) {
    const nightcap::Result<bool> updated =
        update ? nightcap::update::run_startup_update(environment, paths)
               : nightcap::Result<bool>(nightcap::update::find_updater(environment).has_value());
    if (!updated) {
        const std::string reason = nightcap::update::describe_update_failure(updated.error().message);
        std::fprintf(stderr, "nightcap: Roblox update preflight failed: %s\n", reason.c_str());
        (void)nightcap::desktop::ShowFailureDialog(
            environment, "Nightcap could not update or verify the Roblox installation.\n\n" + reason);
        return {};
    }
    std::filesystem::path executable = nightcap::update::active_client_executable(paths);
    if (executable.empty()) {
        std::fprintf(stderr, "nightcap: no Roblox client is installed%s\n",
                     *updated ? "" : ", and nightcap-updater was not found to install one");
    }
    return executable;
}
#endif

}  // namespace

int main(int argc, char** argv, char** envp) {
    if (argc >= 2 && std::string_view(argv[1]) == nightcap::diagnostics::kSessionLogWriterFlag) {
        return nightcap::diagnostics::RunSessionLogWriter(argc, argv);
    }
    g_this_launch = nightcap::instance::this_launch(argc, argv);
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
    for (char** entry = environ; entry != nullptr && *entry != nullptr; ++entry)
        g_launch_environment.emplace_back(*entry);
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
    case nightcap::runtime::CommandMode::kRun: break;
    }
    if (opens_launcher(command, environment, paths)) {
        return open_launcher(environment, paths, nightcap::runtime::LauncherPage::kHome);
    }
#ifdef NIGHTCAP_HAS_UPDATER
    // Roblox updates only in the launcher, which runs this start once it's done; with no launcher, it updates here.
    bool update_here = false;
    if (command.executable_index < 0 && !command.child &&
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
    // A restart drops the link; without --play the bare command would open the launcher.
    if (g_this_launch.arguments.size() == 1) g_this_launch.arguments.emplace_back("--play");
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
    const std::string& link = command.link;
    const bool installed = command.executable_index < 0;
    const int first = installed ? argc : command.executable_index;
#ifndef NIGHTCAP_HAS_UPDATER
    if (installed) {
        std::fputs(nightcap::runtime::CommandLineUsage().c_str(), stderr);
        return 2;
    }
#endif
    std::filesystem::path executable = installed ? std::filesystem::path{} : argv[first];

    std::optional<Session> session;
    ExitReport exit_report;
    Performance performance;
    GameWatch game_watch;
    // After what it changes, so it stops first.
    std::unique_ptr<nightcap::session::LiveConfig> live_config;
    if (child) {
        // A child shares its parent's lock and log, so it needs a live parent.
        const std::optional<nightcap::instance::InstanceDir> parent =
            nightcap::instance::InstanceDir::from_environment();
        const nightcap::Result<bool> held =
            parent ? nightcap::instance::lock_held(parent->lock_path()) : nightcap::Result<bool>(false);
        if (!held || !*held) {
            std::fputs("nightcap: --child needs a running Nightcap to belong to\n", stderr);
            return 1;
        }
        report_launch_policy(launch_policy);
    } else {
        bool forwarded = false;
        session = start_session(environment, paths, &headless, link, &forwarded);
        if (!session) return forwarded ? 0 : 1;
        // While this process has one thread, and after the session log takes stderr.
        nightcap::darwin::prepare_metal_drivers();
        sync_app_menu(environment, paths, session->settings, headless);
        session->support_watch = start_support_watch(session->log, headless);
        report_launch_policy(launch_policy);
        if (!start_performance(session->settings, performance)) return 1;
        nightcap::darwin::set_open_url_source(take_launch_links);
        nightcap::darwin::set_opened_link_observer(note_opened_link);
    }
#ifdef NIGHTCAP_HAS_UPDATER
    if (installed) {
        executable = installed_client(environment, paths, update_here);
        if (executable.empty()) return 1;
        // The client calls into frameworks Nightcap has not finished.
        options.unbound_calls_return_zero = true;
        if (!options.system_root) {
            const char* root = std::getenv("NIGHTCAP_SYSTEM_ROOT");
            if (root != nullptr && root[0] != '\0') {
                options.system_root = root;
            } else {
                const std::filesystem::path installed_root = nightcap::runtime::InstalledSystemRoot();
                options.system_root =
                    installed_root.empty() ? std::filesystem::path(NIGHTCAP_DEFAULT_SYSTEM_ROOT) : installed_root;
            }
        }
    }
#endif

    std::vector<std::string> runner{self_program(), "--child"};
    if (options.unbound_calls_return_zero) runner.push_back("--continue");
    if (headless) runner.push_back("--headless");
    if (options.system_root) {
        runner.push_back("--system-root");
        runner.push_back(std::filesystem::absolute(*options.system_root).string());
    }
    nightcap::darwin::set_spawn_runner(std::move(runner));

    options.unbound_data = [](std::string_view symbol) { return nightcap::darwin::missing_class_address(symbol); };
    nightcap::darwin::attach_thread();
    nightcap::darwin::AudioDevices audio;
    if (session) audio = {session->settings.audio.output_device, session->settings.audio.input_device};
    nightcap::darwin::start_audio(audio);
    nightcap::loader::Linker linker(options);
    linker.add_host_library(nightcap::darwin::make_libsystem());
    linker.add_host_library(nightcap::darwin::make_libobjc());
    linker.add_host_library(nightcap::darwin::make_foundation());
    linker.add_host_library(nightcap::darwin::make_avfoundation());
    linker.add_host_library(nightcap::darwin::make_contacts());
    linker.add_host_library(nightcap::darwin::make_coreml());
    linker.add_host_library(nightcap::darwin::make_usernotifications());
    linker.add_host_library(nightcap::darwin::make_webkit());
    linker.add_host_library(nightcap::darwin::make_forcefeedback());
    linker.add_host_library(nightcap::darwin::make_metal());
    linker.add_host_library(nightcap::darwin::make_corehaptics());
    linker.add_host_library(nightcap::darwin::make_gamecontroller());
    linker.add_host_library(nightcap::darwin::make_corefoundation());
    linker.add_host_library(nightcap::darwin::make_appkit());
    linker.add_host_library(nightcap::darwin::make_quartzcore());
    linker.add_host_library(nightcap::darwin::make_carbon());
    linker.add_host_library(nightcap::darwin::make_coregraphics());
    linker.add_host_library(nightcap::darwin::make_iokit());
    const std::uint64_t video_memory = nightcap::perf::texture_budget_bytes(nightcap::perf::host_memory_bytes());
    nightcap::darwin::set_video_memory_size(video_memory);
    if (!child && !nightcap::darwin::metal_offered()) {
        std::fprintf(stderr, "[nightcap] OpenGL video memory: %llu MiB\n",
                     static_cast<unsigned long long>(video_memory >> 20));
    }
    linker.add_host_library(nightcap::darwin::make_security());
    linker.add_host_library(nightcap::darwin::make_coretext());
    linker.add_host_library(nightcap::darwin::make_coreaudio());
    linker.add_host_library(nightcap::darwin::make_audiotoolbox());
    linker.add_host_library(nightcap::darwin::make_corevideo());
    linker.add_host_library(nightcap::darwin::make_iosurface());
    linker.add_host_library(nightcap::darwin::make_coremedia());
    linker.add_host_library(nightcap::darwin::make_videotoolbox());
    linker.add_host_library(nightcap::darwin::make_opengl());
    linker.add_host_library(nightcap::darwin::make_systemconfiguration());
    linker.add_host_library(nightcap::darwin::make_coreservices());
    linker.add_host_library(nightcap::darwin::make_libbsm());
    linker.add_host_library(nightcap::darwin::make_libresolv());
    if (!headless) {
        // A child's windows are not the game's, so only the session keeps geometry.
        std::filesystem::path window_state;
        if (!child) window_state = paths.state_root() / "window-state.json";
        nightcap::darwin::set_appkit_backend(
            nightcap::darwin::appkit::make_sdl_backend(window_state, session && session->settings.input.system_cursor));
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
    // Checked on unpatched code: a patched site no longer matches its own pattern.
    if (nightcap::runtime::enabled(environment, "NIGHTCAP_ISOLATED_CANARY")) {
        nightcap::run::report_client_patterns(linker.images().front().header_address);
    }
    nightcap::run::apply_client_patches(executable.filename().string(), linker.images().front().header_address);
    if (session) {
        static const std::vector<std::string_view> update_flags = nightcap::run::UpdatePromptFlagNames();
        nightcap::run::install_flag_allowance(linker.images().front().header_address, update_flags);
        static const std::vector<std::string_view> thumbnail_flags = nightcap::run::ThumbnailFlagNames();
        nightcap::run::install_flag_allowance(linker.images().front().header_address, thumbnail_flags);
        static const std::vector<std::string_view> msaa_flags = nightcap::run::MsaaFlagNames();
        nightcap::run::install_flag_allowance(linker.images().front().header_address, msaa_flags);
    }
#ifdef NIGHTCAP_HAS_VR
    if (session)
        session->vr = nightcap::run::StartVr(session->settings.vr, linker.images().front().header_address, headless);
#else
    if (session && session->settings.vr.mode != nightcap::config::VrMode::kOff) {
        std::fputs("[vr] this Nightcap was built without VR; starting on the desktop\n", stderr);
    }
#endif
    nightcap::darwin::set_linker(&linker);
    g_linker = &linker;
    install_crash_report();
    install_quit_signals();
    const std::filesystem::path bundle =
        std::filesystem::canonical(executable).parent_path().parent_path().parent_path();
    if (bundle.extension() == ".app") nightcap::darwin::set_main_bundle_path(bundle.string());
    if (session)
        nightcap::darwin::set_relaunch_handler(std::filesystem::absolute(executable).string(), keep_relaunch_link);
    if (session) {
        nightcap::run::install_cookie_storage(environment, paths);
        nightcap::darwin::set_exit_observer(on_client_exit);
        if (!headless) g_alert_dialogs = nightcap::desktop::DialogHelper::Find(environment);
        if (g_alert_dialogs) nightcap::darwin::set_alert_handler(ask_alert);
    }
#ifdef NIGHTCAP_HAS_DESKTOP_GIO
    if (session && !headless) {
        nightcap::darwin::set_notification_handler(nightcap::desktop::ShowDesktopNotification);
        nightcap::darwin::set_browser_handler(nightcap::desktop::OpenInDesktopBrowser);
    }
#endif
    if (session && !prepare_client_files(environment, paths, *session, bundle)) return 1;
    if (session) {
        const nightcap::runtime::TextRead client_settings =
            nightcap::runtime::ReadTextFile(paths.state_root() / "ClientAppSettings.json", true, 1 << 22);
        nightcap::run::install_frm_profile(linker.images().front().header_address,
                                           client_settings && !client_settings.missing ? client_settings.text : "",
                                           session->settings.performance.cull_small_shadows);
        const nightcap::config::GraphicsSettings& graphics = session->settings.graphics;
        nightcap::darwin::set_metal_gpu(graphics.gpu);
        // A scaled world without an upscaler is only the client's blurry stretch.
        const auto kind = graphics.upscaler == nightcap::config::Upscaler::kFsr3
                              ? nightcap::upscale::UpscalerKind::kFsr3
                              : nightcap::upscale::UpscalerKind::kSgsr2;
        const char* const name = nightcap::upscale::UpscalerName(kind);
        const bool wanted = graphics.upscaler != nightcap::config::Upscaler::kOff && graphics.render_scale < 100;
        const bool metal = wanted && nightcap::darwin::metal_offered();
        if (wanted && !metal) std::fprintf(stderr, "[upscale] %s needs Metal; the 3D world is drawn at 100%%\n", name);
        // The patch log says why when this client has no scale lookup to patch.
        const bool upscaling =
            metal && nightcap::run::install_render_scale(linker.images().front().header_address, graphics.render_scale);
        const int sharpness = nightcap::config::EffectiveSharpness(graphics);
        if (sharpness > 0 && !upscaling && !nightcap::darwin::metal_offered()) {
            std::fprintf(stderr, "[upscale] SA-RCAS needs Metal; the 3D world is not sharpened\n");
        }
        nightcap::darwin::set_metal_scene_sharpness(sharpness);
        const bool smoothing = graphics.upscaler == nightcap::config::Upscaler::kOff &&
                               graphics.anti_aliasing != nightcap::config::AntiAliasing::kOff;
        constexpr auto temporal = nightcap::upscale::UpscalerKind::kTaa;
        const bool smaa = graphics.anti_aliasing == nightcap::config::AntiAliasing::kSmaa;
        const char* const smoother = smaa ? "SMAA" : nightcap::upscale::UpscalerName(temporal);
        if (smoothing && nightcap::darwin::metal_offered()) {
            if (smaa) {
                nightcap::darwin::set_metal_scene_smaa();
            } else {
                nightcap::darwin::set_metal_scene_anti_aliasing(temporal);
            }
            std::fprintf(stderr, "[upscale] %s anti-aliases the 3D world under Metal\n", smoother);
        } else {
            if (smoothing) {
                std::fprintf(stderr, "[upscale] %s needs Metal; the 3D world is not anti-aliased\n", smoother);
            }
            nightcap::darwin::set_metal_scene_upscaling(upscaling, kind,
                                                        [] { nightcap::run::restore_full_render_scale(); });
        }
        if (upscaling) std::fprintf(stderr, "[upscale] %s upscales the 3D world under Metal\n", name);
        const bool bloom_changed = graphics.bloom < 100 || graphics.bloom_threshold > 0;
        if (bloom_changed && !nightcap::darwin::metal_offered()) {
            std::fputs("[bloom] bloom settings need Metal; bloom stays as the game sets it\n", stderr);
        } else if (bloom_changed) {
            nightcap::darwin::set_metal_bloom(graphics.bloom, graphics.bloom_threshold,
                                              bundle / "Contents/Resources/shaders/shaders_metal_osx.pack");
        }
    }
    if (session && nightcap::run::fflags_trace_enabled(environment)) {
        nightcap::run::install_fflags_trace(linker.images().front().header_address);
    }
    if (session) nightcap::run::install_http_failure_body(linker.images().front().header_address);
    if (session) watch_game(session->settings, paths, bundle, headless, game_watch);
    if (session) {
        auto started =
            nightcap::session::LiveConfig::Start(paths.config_file(), session->settings, session->file_settings,
                                                 [&performance, &game_watch](const nightcap::config::Settings& before,
                                                                             const nightcap::config::Settings& after) {
                                                     apply_live_settings(before, after, performance, game_watch);
                                                 });
        if (started) {
            live_config = std::move(*started);
        } else {
            std::fprintf(stderr, "[nightcap] config changes need a restart: %s\n", started.error().message.c_str());
        }
    }
#ifdef NIGHTCAP_HAS_SERVER_INFO_OVERLAY
    if (session && !headless) nightcap::run::install_rtt_hook(linker.images().front().header_address);
#endif
    if (session && !headless) nightcap::run::install_title_bar_patch(linker.images().front().header_address);
    if (session && !headless && nightcap::run::install_back_button(linker.images().front().header_address)) {
        nightcap::darwin::appkit::set_back_action(&nightcap::run::press_back_button);
    }
    if (session && session->settings.assets.overlay) {
        const std::filesystem::path resources = bundle / "Contents/Resources";
        nightcap::run::install_legacy_content_hook(
            linker.images().front().header_address, [&resources](std::string_view content_path) {
                for (const char* root : {"content", "ExtraContent", "PlatformContent/pc"}) {
                    if (nightcap::darwin::overlay_replaces(resources / root / std::filesystem::path(content_path)))
                        return true;
                }
                return false;
            });
    }
    nightcap::darwin::KeepMainThreadOnPerformanceCoresAfter(std::chrono::seconds(10));
    if (const char* report = std::getenv("NIGHTCAP_MEMORY_REPORT"); report != nullptr) {
        std::fprintf(stderr, "[memory] client image at %#llx\n",
                     static_cast<unsigned long long>(linker.images().front().header_address));
        nightcap::darwin::StartMemoryReport(static_cast<unsigned>(std::strtoul(report, nullptr, 10)));
    }
#ifdef NIGHTCAP_HAS_SKY_PACK
    if (session && session->settings.assets.overlay) {
        if (nightcap::settings::HasCustomSky(paths.asset_overlay_dir())) {
            nightcap::run::install_sky_hook(linker.images().front().header_address);
        }
    }
#endif

    std::string executable_arg = executable.string();
    std::vector<char*> args(argv + first, argv + argc);
    if (installed) args.push_back(executable_arg.data());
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
    std::fflush(nullptr);
    exit_report.status = status;
    return status;
}
