// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <dlfcn.h>
#include <fcntl.h>
#include <malloc.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <clocale>
#include <thread>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <unistd.h>
#include <vector>

#include "client_flags.h"
#include "launch_flags.h"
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
#include "nightcap/instance/app_cache.h"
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
#ifdef NIGHTCAP_HAS_PLATFORM
#include "nightcap/platform/application.h"
#endif
#include "nightcap/diagnostics/session_log.h"
#include "nightcap/diagnostics/support_bundle.h"
#include "nightcap/graphics/custom_font.h"
#include "nightcap/settings/replacements.h"
#include "nightcap/graphics/pacing.h"
#include "nightcap/graphics/present_mode_policy.h"
#include "nightcap/metal/layer.h"
#include "nightcap/network/ca_bundle.h"
#include "nightcap/runtime/helper_program.h"
#include "nightcap/runtime/launch_options.h"
#include "nightcap/runtime/macho_program.h"
#include "cookie_storage.h"
#include "studio_mcp.h"
#ifdef NIGHTCAP_HAS_VR
#include "vr_flags.h"
#endif
#include "nightcap/runtime/roblox_theme.h"
#include "nightcap/perf/cpu_cores.h"
#include "nightcap/perf/frame_rate.h"
#include "nightcap/perf/vrr.h"
#include "nightcap/perf/saved_graphics.h"
#include "nightcap/perf/game_mode.h"
#include "nightcap/perf/host_hardware.h"
#include "nightcap/perf/memory_watch.h"
#ifdef NIGHTCAP_HAS_SDL
#include <SDL3/SDL_video.h>

#include "nightcap/platform/application.h"
#include "nightcap/platform/display_refresh.h"
#endif
#ifdef NIGHTCAP_HAS_DESKTOP_GIO
#include "nightcap/desktop/appearance.h"
#include "nightcap/desktop/browser.h"
#include "nightcap/desktop/files.h"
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
#include "nightcap/overlay/editor.h"
#include "nightcap/session/overlay_text.h"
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
std::atomic<std::weak_ptr<nightcap::instance::Channel>> g_channel;
std::vector<std::string> g_unbrokered_links;
bool g_relaunch_pending = false;
std::optional<nightcap::desktop::DialogHelper> g_alert_dialogs;
// The CPU set before performance.cpu_cores, once the limit is on.
cpu_set_t g_cpus_before_limit;
std::atomic<bool> g_cpus_limited{false};

bool g_launch_wrapped = false;
int g_launch_supervisor = -1;
std::vector<std::string> g_wrapped_arguments;
std::vector<char*> g_wrapped_argv;

// Takes what the Nightcap outside the launch options handed over, and keeps it from what this one starts.
void take_launch_handoff(int& argc, char**& argv) {
    namespace rt = nightcap::runtime;
    g_launch_wrapped = std::getenv(rt::kLaunchWrappedVariable) != nullptr;
    if (g_launch_wrapped) {
        if (const char* fd = std::getenv(rt::kLaunchSupervisorVariable)) {
            int value = -1;
            std::from_chars(fd, fd + std::strlen(fd), value);
            if (value > 2 && ::fcntl(value, F_SETFD, FD_CLOEXEC) == 0) g_launch_supervisor = value;
        }
        const char* text = std::getenv(rt::kLaunchArgumentsVariable);
        if (text != nullptr) {
            g_wrapped_arguments.emplace_back(argv[0]);
            for (std::string& argument : rt::DecodePendingJoin(text))
                g_wrapped_arguments.push_back(std::move(argument));
            // Words the wrapper puts after %command% follow the handed-over arguments.
            for (int index = 1; index < argc; ++index) g_wrapped_arguments.emplace_back(argv[index]);
            for (std::string& argument : g_wrapped_arguments) g_wrapped_argv.push_back(argument.data());
            g_wrapped_argv.push_back(nullptr);
            argc = static_cast<int>(g_wrapped_arguments.size());
            argv = g_wrapped_argv.data();
        }
    }
    unsetenv(rt::kLaunchWrappedVariable);
    unsetenv(rt::kLaunchSupervisorVariable);
    unsetenv(rt::kLaunchArgumentsVariable);
}

// A wrapper such as gamescope ends what its game leaves behind, so the Nightcap outside it runs the restart.
bool restart_outside_wrapper(const std::vector<std::string>& arguments) {
    if (g_launch_supervisor < 0) return false;
    std::string message = nightcap::runtime::EncodePendingJoin(arguments);
    if (message.empty() && !arguments.empty()) return false;
    message.push_back('\0');
    for (std::size_t sent = 0; sent < message.size();) {
        // A socket, so an outer Nightcap that is gone is an error here rather than a SIGPIPE that ends the game.
        const ssize_t n = ::send(g_launch_supervisor, message.data() + sent, message.size() - sent, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        sent += static_cast<std::size_t>(n);
    }
    return true;
}

// A Nightcap started from this one inherits the forking thread's CPU set, so it gets the set from before the limit
// and applies its own settings to that.
nightcap::Result<void> spawn_with_cpus_before_limit(const nightcap::instance::LaunchCommand& command) {
    if (!g_cpus_limited.load(std::memory_order_acquire)) return nightcap::instance::spawn_after_exit(command);
    nightcap::Result<void> started;
    nightcap::perf::WithThreadCpus(g_cpus_before_limit,
                                   [&] { started = nightcap::instance::spawn_after_exit(command); });
    return started;
}

#ifdef NIGHTCAP_HAS_DESKTOP_GIO
bool hand_file_to_desktop(nightcap::darwin::FileRequest request, const std::string& path) {
    switch (request) {
    case nightcap::darwin::FileRequest::kOpen: return nightcap::desktop::OpenLocalFile(path);
    case nightcap::darwin::FileRequest::kShowInFolder: return nightcap::desktop::ShowInFolder(path);
    case nightcap::darwin::FileRequest::kTrash: return nightcap::desktop::MoveToTrash(path);
    }
    return false;
}
#endif

std::optional<std::size_t> ask_alert(const nightcap::darwin::AlertRequest& alert) {
    if (!g_alert_dialogs) return std::nullopt;
    return g_alert_dialogs->Ask(alert.message, alert.informative, alert.buttons);
}
std::optional<std::string> ask_color(const std::string& color, const std::stop_token& stop) {
    return g_alert_dialogs->PickColor(color, stop);
}

std::vector<std::string> ask_files(const nightcap::darwin::appkit::FilePanel& panel) {
    using Panel = nightcap::darwin::appkit::FilePanel;
    using Question = nightcap::desktop::FileQuestion;
    Question question;
    question.kind = panel.kind == Panel::Kind::kSave     ? Question::Kind::kSave
                    : panel.kind == Panel::Kind::kFolder ? Question::Kind::kFolder
                    : panel.many                         ? Question::Kind::kOpenMany
                                                         : Question::Kind::kOpen;
    question.title = panel.title;
    question.accept = panel.accept;
    if (!panel.folder.empty()) question.location = panel.folder + (panel.folder.ends_with('/') ? "" : "/");
    question.location += panel.name;
    for (const nightcap::darwin::appkit::FileType& type : panel.types) {
        std::string patterns;
        for (const std::string& extension : type.extensions) patterns += (patterns.empty() ? "*." : " *.") + extension;
        // Qt reads the patterns from the last brackets, which the name may already have.
        const std::string name = type.name.substr(0, type.name.find(" ("));
        question.types.push_back(name + " (" + (patterns.empty() ? "*" : patterns) + ")");
    }
    return g_alert_dialogs->PickFiles(question);
}

std::string self_program() {
    const char* self = std::getenv("NIGHTCAP_RUN_BIN");
    return self != nullptr && self[0] == '/' && access(self, X_OK) == 0
               ? std::string(self)
               : std::filesystem::read_symlink("/proc/self/exe").string();
}

std::filesystem::path studio_mcp_launcher(const nightcap::runtime::Paths& paths) {
    return paths.data_root() / "studio" / "StudioMCP";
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

// Each sign-in this Studio sent to the browser, and where its answer arrives.
class SignIns {
public:
    void expect(const std::string& url) {
        const std::string key = nightcap::instance::studio_sign_in_key(url);
        const auto dir = nightcap::instance::InstanceDir::from_environment();
        if (key.empty() || !dir) return;
        nightcap::instance::ChannelOptions options;
        options.opens = nightcap::instance::is_studio_sign_in_link;
        options.sign_in_key = key;
        const std::lock_guard hold(mutex_);
        // The page opened a second time.
        std::erase_if(waiting_, [&](const Waiting& one) { return one.key == key; });
        auto started = nightcap::instance::Channel::start(*dir, std::move(options));
        if (!started) {
            std::fprintf(stderr, "[nightcap] sign-in: %s\n", started.error().message.c_str());
            return;
        }
        // Earlier tries stay open in browser tabs, and any of them may be the one finished.
        constexpr std::size_t kMostTries = 8;
        if (waiting_.size() == kMostTries) waiting_.erase(waiting_.begin());
        waiting_.push_back({key, std::move(*started)});
    }

    std::vector<std::string> take() {
        const std::lock_guard hold(mutex_);
        std::vector<std::string> links;
        for (const Waiting& one : waiting_) {
            for (std::string& link : one.channel->take_links()) links.push_back(std::move(link));
        }
        return links;
    }

private:
    struct Waiting {
        std::string key;
        std::shared_ptr<nightcap::instance::Channel> channel;
    };
    std::mutex mutex_;
    std::vector<Waiting> waiting_;
};

SignIns& sign_ins() {
    static SignIns all;
    return all;
}

std::vector<std::string> take_launch_links() {
    std::vector<std::string> links = std::exchange(g_unbrokered_links, {});
    if (const std::shared_ptr<nightcap::instance::Channel> channel = g_channel.load().lock()) {
        for (std::string& queued : channel->take_links()) links.push_back(std::move(queued));
    }
    return links;
}

// Studio's queue holds place files and sign-in links; each source takes its own kind and leaves the other.
std::vector<std::string> take_studio(bool (*wanted)(std::string_view)) {
    static std::vector<std::string> waiting;
    for (std::string& item : take_launch_links()) waiting.push_back(std::move(item));
    const auto taken = std::ranges::stable_partition(waiting, [&](const std::string& item) { return !wanted(item); });
    std::vector<std::string> items(std::make_move_iterator(taken.begin()), std::make_move_iterator(taken.end()));
    waiting.erase(taken.begin(), taken.end());
    return items;
}

std::string g_studio_executable;

void open_studio_copy(const nightcap::instance::StudioPlace& place) {
    nightcap::darwin::SpawnRequest request;
    request.program = g_studio_executable;
    request.arguments = {
        g_studio_executable,
        "-task",
        "EditPlace",
        "-placeId",
        std::to_string(place.place_id),
        "-universeId",
        std::to_string(place.universe_id)};
    pid_t pid = 0;
    if (const int error = nightcap::darwin::spawn_process(request, &pid); error != 0) {
        std::fprintf(stderr, "[nightcap] cannot open another Studio: %s\n", std::strerror(error));
        return;
    }
    std::thread([pid] {
        while (::waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {
        }
    }).detach();
}

std::vector<std::string> take_studio_places() {
    for (const std::string& link : take_studio(nightcap::instance::is_studio_edit_link)) {
        if (const auto place = nightcap::instance::studio_edit_place(link)) open_studio_copy(*place);
    }
    return take_studio(nightcap::instance::is_roblox_place_path);
}

// Whether this Studio sent a sign-in to the browser. Only the Studio that asked can finish it: the other half of the
// login code never leaves its memory.
std::atomic<bool> g_asked_browser{false};

#ifdef NIGHTCAP_HAS_DESKTOP_GIO
bool open_for_studio(const std::string& url) {
    if (url.contains("roblox-studio-auth")) {
        g_asked_browser.store(true);
        sign_ins().expect(url);
    }
    return nightcap::desktop::OpenInDesktopBrowser(url);
}
#endif

void say_sign_in_ended() {
    std::fputs("[nightcap] the sign-in from the browser belongs to a Studio that was closed\n", stderr);
#ifdef NIGHTCAP_HAS_DESKTOP_GIO
    nightcap::desktop::ShowDesktopNotification(
        "Sign in to Studio again",
        "Studio was closed before the sign-in finished. Choose Login via Browser once more.");
#endif
}

std::vector<std::string> take_studio_sign_ins() {
    std::vector<std::string> links = take_studio(nightcap::instance::is_studio_sign_in_link);
    if (!links.empty() && !g_asked_browser.load()) say_sign_in_ended();
    for (std::string& answer : sign_ins().take()) links.push_back(std::move(answer));
    return links;
}

void open_after_exit(std::string link) {
    if (restart_outside_wrapper({link})) return;
    const std::string self = self_program();
    std::fflush(nullptr);
    const nightcap::Result<void> started =
        spawn_with_cpus_before_limit({self, {self, std::move(link)}, g_launch_environment, {}});
    if (!started) {
        std::fprintf(stderr, "nightcap: cannot restart for the join link: %s\n", started.error().message.c_str());
    }
}

constexpr std::chrono::seconds kQuitGrace{15};
std::atomic<bool> g_hosting_studios{false};

void quit_app() {
    static std::atomic<bool> asked{false};
    if (asked.exchange(true)) return;
    nightcap::darwin::request_app_quit();
    std::thread([] {
        std::this_thread::sleep_for(kQuitGrace);
        if (g_hosting_studios.load()) return;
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
    const std::vector<std::string> arguments(
        g_this_launch.arguments.begin() + std::min<std::ptrdiff_t>(1, std::ssize(g_this_launch.arguments)),
        g_this_launch.arguments.end());
    const nightcap::Result<void> started =
        restart_outside_wrapper(arguments) ? nightcap::Result<void>{} : spawn_with_cpus_before_limit(g_this_launch);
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

// Roblox's crash handler hears first: report_crash isn't async-signal-safe and can hang.
void on_crash(int sig, siginfo_t* info, void* context) {
    const int saved_errno = errno;
    if (nightcap::darwin::raise_mach_exception(sig, info, context)) {
        errno = saved_errno;
        return;
    }
    nightcap::darwin::raise_mach_crash(sig, info, context);
    report_crash(sig, info, context);
    _exit(128 + sig);
}

// An abort, such as glibc's on a corrupt heap, is reported, then raised again
// so it still ends the process as an abort.
void on_abort(int sig, siginfo_t* info, void* context) {
    nightcap::darwin::raise_mach_crash(sig, info, context);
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
    for (int sig : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGTRAP}) sigaction(sig, &action, nullptr);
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
    nightcap::darwin::flush_user_defaults();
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
    // The game's alone; Studio runs beside it without one.
    std::optional<nightcap::runtime::RobloxDataLock> data_lock;
    nightcap::diagnostics::SessionLog log;
    // Let go once the channel has stopped, for a copy of Studio that waits to take over.
    std::optional<nightcap::instance::InstanceLock> front;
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
    std::unique_ptr<nightcap::overlay::KeysOverlay> keys;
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
    // window.close_on_leave, which the config thread changes live.
    std::atomic<bool> close_on_leave{false};
    nightcap::session::ClientLogTail tail;
    // Only the tail's thread reads lines.
    nightcap::session::GameEventReader events;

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
    if (after.input.system_cursor != before.input.system_cursor) {
        nightcap::darwin::appkit::set_system_cursors(after.input.system_cursor);
        std::fprintf(stderr, "[input] system cursor %s\n", after.input.system_cursor ? "on" : "off");
    }
    if (after.input.anti_afk != before.input.anti_afk) {
        nightcap::darwin::appkit::set_anti_afk(after.input.anti_afk);
        std::fprintf(stderr, "[input] anti-AFK %s\n", after.input.anti_afk ? "on" : "off");
    }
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
    if (after.window.title != before.window.title) nightcap::darwin::appkit::set_game_title(after.window.title);
    watch.close_on_leave = after.window.close_on_leave;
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
    keys.reset();
    nightcap::overlay::SetEditor(nullptr);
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
    if (event.kind == nightcap::session::GameEvent::Kind::kServer) {
        std::fprintf(stderr, "%s\n", nightcap::session::DescribeServerJoin(event).c_str());
    }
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
    if (close_on_leave && nightcap::session::PlayerLeft(event)) {
        std::fputs("[nightcap] left the game, so Nightcap closes (window.close_on_leave)\n", stderr);
        quit_app();
    }
#ifdef NIGHTCAP_HAS_SERVER_INFO_OVERLAY
    if (overlay != nullptr) overlay->OnGameEvent(event);
    if (keys != nullptr && (event.kind == Kind::kPlaying || event.kind == Kind::kLeft)) {
        keys->SetInGame(event.kind == Kind::kPlaying);
    }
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

std::filesystem::path client_bundle(const nightcap::runtime::Paths& paths);

// The CA file Roblox reads in place of its own; Nightcap's lookups trust the same.
std::optional<std::filesystem::path> roblox_ca_bundle(const nightcap::config::Settings& settings,
                                                      const nightcap::runtime::Paths& paths) {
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
        options.stack = nightcap::overlay::Stack::Create(paths.state_root() / "overlay.json");
        options.settings = settings.overlay;
        options.config_file = paths.config_file();
        options.font_folder = bundle / "Contents/Resources/content/fonts";
        options.geo_cache_file = paths.cache_root() / "geo.json";
        const nightcap::session::ServerList played =
            nightcap::session::ReadServerHistory(nightcap::session::ServerHistoryFile(paths.state_root()));
        const auto known = std::ranges::find_if(
            played, [](const nightcap::session::PastServer& server) { return !server.region.empty(); });
        if (known != played.end()) options.last_place = known->region;
#ifdef NIGHTCAP_HAS_ONLINE_LOOKUPS
        nightcap::network::HttpOptions geo_http = http_options(settings, paths);
        geo_http.body_limit = nightcap::session::kLongestServerList;
        auto http = std::make_shared<nightcap::network::HttpClient>(std::move(geo_http));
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
        auto editor = std::make_shared<nightcap::overlay::Editor>(
            options.stack, nightcap::session::MakeTextDrawer(options.font_folder), &nightcap::session::KeyName);
        // A font of its own: its thread draws while edit mode does.
        watch.keys = std::make_unique<nightcap::overlay::KeysOverlay>(
            options.stack, nightcap::session::MakeTextDrawer(options.font_folder));
        options.on_settings = [editor, &watch](const nightcap::config::OverlaySettings& now) {
            editor->SetKey(static_cast<std::uint32_t>(now.edit_key));
            watch.keys->Apply(nightcap::session::KeysFrom(now));
        };
        options.on_place = [&watch](const std::string& place) { watch.OnRegion(place); };
        watch.overlay = std::make_unique<nightcap::session::ServerInfoOverlay>(std::move(options));
        editor->SetControls(watch.overlay->Controls());
        nightcap::overlay::SetEditor(std::move(editor));
        watch.overlay->Start();
    }
#else
    (void)bundle;
    (void)headless;
#endif
    watch.history_file = nightcap::session::ServerHistoryFile(paths.state_root());
    watch.history_keep = static_cast<std::size_t>(settings.launcher.server_history);
    watch.close_on_leave = settings.window.close_on_leave;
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
            if (const std::optional<nightcap::session::GameEvent> event = watch.events.Read(line)) {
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
    return true;
}

// Unknown counts as yes; only a definite no turns the VRR limit off.
bool any_screen_can_do_vrr() {
    return nightcap::perf::VrrScreen(nightcap::perf::ReadVrrConnectors(), {}) !=
           nightcap::perf::VrrScreenState::kIncapable;
}

// Studio is opened from the app menu or a file manager, where nobody reads stderr.
void show_studio_failure(const nightcap::runtime::Environment& environment, bool headless, const std::string& message) {
    if (!headless) (void)nightcap::desktop::ShowFailureDialog(environment, "Studio could not start.\n\n" + message);
}

// The number of the lock a Studio hands to the copies it starts.
constexpr char kStudioLockVariable[] = "NIGHTCAP_STUDIO_LOCK";

// Held by the Studio that answers for the others: the first, then a copy once that one closes.
std::filesystem::path studio_front_path(const nightcap::instance::InstanceDir& dir) {
    return dir.path() / "front.lock";
}

nightcap::instance::ChannelOptions studio_channel_options() {
    nightcap::instance::ChannelOptions options;
    options.on_quit = quit_app;
    options.opens = nightcap::instance::opens_in_studio;
    // A restart's new Studio waits for this one to close.
    options.on_raise = [](const std::string& token) {
        return !g_restarting.load() && nightcap::darwin::bring_app_to_front(std::chrono::seconds(1), token);
    };
    return options;
}

// So Studio counts as open until its last copy closes.
void share_studio_lock(const nightcap::instance::InstanceLock& lock) {
    nightcap::darwin::set_spawn_descriptor("RobloxStudio", kStudioLockVariable, lock.descriptor());
}

// The lock this copy was started with. It stays open until the process ends, and goes on to copies of its own.
void keep_studio_lock(const nightcap::instance::InstanceDir& dir) {
    const char* const number = std::getenv(kStudioLockVariable);
    if (number == nullptr) return;
    auto lock = nightcap::instance::InstanceLock::adopt(dir.lock_path(), std::atoi(number));
    unsetenv(kStudioLockVariable);
    if (!lock) {
        std::fprintf(stderr, "[nightcap] Studio's lock: %s\n", lock.error().message.c_str());
        return;
    }
    static std::optional<nightcap::instance::InstanceLock> kept;
    kept.emplace(std::move(*lock));
    share_studio_lock(*kept);
}

// Test servers and clients close with the test, so they never answer for Studio.
bool runs_a_test(std::span<char* const> arguments) {
    for (std::size_t i = 0; i + 1 < arguments.size(); ++i) {
        if (std::string_view(arguments[i]) != "-task") continue;
        const std::string_view task = arguments[i + 1];
        return task.starts_with("Start") || task == "RunScript";
    }
    return false;
}

// Answers for Studio once the one before this copy has closed: its window to the front, places and sign-ins to open.
void answer_when_first_closes(const nightcap::instance::InstanceDir& dir) {
    std::thread([dir] {
        for (;;) {
            static std::optional<nightcap::instance::InstanceLock> front;
            auto taken = nightcap::instance::InstanceLock::acquire(studio_front_path(dir));
            if (taken && taken->owned()) {
                front.emplace(std::move(*taken));
                break;
            }
            if (!taken) {
                std::fprintf(stderr, "[nightcap] %s\n", taken.error().message.c_str());
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }
        auto started = nightcap::instance::Channel::start(dir, studio_channel_options());
        if (!started) {
            std::fprintf(stderr, "[nightcap] links opened later will not reach this Studio: %s\n",
                         started.error().message.c_str());
            return;
        }
        // Until the process ends: Studio's exit runs no destructors of ours in order.
        static std::shared_ptr<nightcap::instance::Channel> channel;
        channel = std::move(*started);
        g_channel = channel;
        std::fputs("[nightcap] the first Studio closed; this one takes its place\n", stderr);
    }).detach();
}

struct FirstStudio {
    pid_t pid = 0;
    Session* session = nullptr;
} g_first_studio;

// Run as the first Studio ends, before anything of the client's is torn down: its process stays until the copies close.
void host_other_studios() {
    static std::atomic<bool> done{false};
    // A forked child has this too. A restart's new Studio waits for this process to end.
    if (::getpid() != g_first_studio.pid || g_restarting.load() || done.exchange(true)) return;
    g_hosting_studios = true;
    const bool hub = nightcap::darwin::retire_mach_session();
    // A copy that is still open takes over links and raising.
    g_channel.store({});
    g_first_studio.session->channel.reset();
    g_first_studio.session->front.reset();
    const std::filesystem::path lock = g_first_studio.session->lock.path();
    // Every copy was started holding this lock, so letting go of it here leaves it held while one is open.
    {
        const nightcap::instance::InstanceLock released = std::move(g_first_studio.session->lock);
    }
    if (!hub) return;
    std::fflush(nullptr);
    for (;;) {
        const nightcap::Result<bool> open = nightcap::instance::lock_held(lock);
        if (!open || !*open) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
}

// Config, instance lock, network setup and session log, in that order, so a
// second launch hands its link over without touching files the running one
// uses, and leaves no log behind. Returns nothing when the launch must stop.
// `link` is the place file or sign-in link to open when `studio` is set; `experience` names a published place, if asked.
std::optional<Session> start_session(const nightcap::runtime::Environment& environment,
                                     const nightcap::runtime::Paths& paths, bool* headless, const std::string& link,
                                     bool* forwarded, bool studio, const std::string& experience) {
    const auto say = [&](const std::string& message) {
        std::fprintf(stderr, "nightcap: %s\n", message.c_str());
        if (studio) show_studio_failure(environment, *headless, message);
    };
    const nightcap::config::BootstrapResult bootstrapped =
        nightcap::config::EnsureConfigFile(paths.config_file(), paths.config_file_0x());
    if (!bootstrapped) {
        say(paths.config_file().string() + ": " + bootstrapped.error);
        return std::nullopt;
    }
    nightcap::session::LaunchConfig launch = nightcap::session::LoadAtLaunch(environment, paths.config_file());
    const nightcap::config::LoadResult& config = launch.loaded;
    if (!config) {
        say(paths.config_file().string() + ": " + config.error);
        return std::nullopt;
    }
    nightcap::config::Settings settings = config.settings;
    // The saved settings are the Player's; Studio keeps only how to connect and where sign-ins live.
    if (studio) {
        settings = {};
        settings.network = config.settings.network;
        settings.auth = config.settings.auth;
        settings.studio = config.settings.studio;
        settings.window.high_dpi = true;
    }

    // The updater's test launch runs beside the user's session, on its own lock.
    (void)nightcap::runtime::Paths::EnsureDirectory(paths.state_root());
    const bool canary = nightcap::runtime::enabled(environment, "NIGHTCAP_ISOLATED_CANARY");
    // Studio runs beside the Player, on its own lock, and never takes the Player's links.
    const auto dir = canary   ? nightcap::instance::InstanceDir::at(paths.state_root() / "canary")
                     : studio ? nightcap::instance::InstanceDir::at(paths.state_root() / "studio")
                              : instance_dir_for(paths);
    if (!dir) {
        say(dir.error().message);
        return std::nullopt;
    }
    const bool hands_item = studio && !canary && !link.empty();
    // A cache clear holds Studio's lock for as long as it runs.
    constexpr std::chrono::seconds kCacheClear{5};
    auto lock = nightcap::instance::InstanceLock::acquire_within(dir->lock_path(), std::chrono::seconds(0));
    if (lock && !lock->owned() && !experience.empty()) {
        lock = nightcap::instance::InstanceLock::acquire_within(dir->lock_path(), std::chrono::seconds(1));
        if (lock && !lock->owned() && nightcap::instance::describe(*dir)) {
            if (const auto sent = nightcap::instance::send_link(*dir, experience, kCacheClear); !sent) {
                say("Could not ask the open Studio for another window: " + sent.error().message);
                return std::nullopt;
            }
            std::fputs("nightcap: asked the running Studio to open the place\n", stderr);
            *forwarded = true;
            return std::nullopt;
        }
        if (lock && !lock->owned())
            lock = nightcap::instance::InstanceLock::acquire_within(dir->lock_path(), kCacheClear);
    } else if (lock && !lock->owned() && studio && !canary && !hands_item) {
        // Until it's open: Studio may still be starting, or closing for a restart that this launch is.
        const std::string click = environment.GetOr("XDG_ACTIVATION_TOKEN", "");
        const auto until = std::chrono::steady_clock::now() + kCacheClear;
        while (lock && !lock->owned() && std::chrono::steady_clock::now() < until) {
            if (nightcap::instance::request_raise(*dir, click)) {
                std::fputs("nightcap: Studio is already open; brought its window to the front\n", stderr);
                *forwarded = true;
                return std::nullopt;
            }
            lock = nightcap::instance::InstanceLock::acquire_within(dir->lock_path(), std::chrono::milliseconds(250));
        }
        if (lock && !lock->owned() && nightcap::instance::describe(*dir)) {
            std::fputs("nightcap: Studio is already open, but busy\n", stderr);
            *forwarded = true;
            return std::nullopt;
        }
    }
    if (lock && !lock->owned() && hands_item) {
        const bool sign_in = nightcap::instance::is_studio_sign_in_link(link);
        if ((sign_in ? nightcap::instance::send_link : nightcap::instance::send_place)(*dir, link, kCacheClear)) {
            std::fprintf(stderr, "nightcap: handed the %s to the running Studio\n", sign_in ? "sign-in" : "place");
            *forwarded = true;
            return std::nullopt;
        }
        lock = nightcap::instance::InstanceLock::acquire_within(dir->lock_path(), kCacheClear);
    }
    if (!lock) {
        say(lock.error().message);
        return std::nullopt;
    }
    if (!lock->owned() && !link.empty() && !canary && !studio) {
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
        say(studio ? "Another Studio is still open, or its cache is being cleared." : "Nightcap is already running");
        return std::nullopt;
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
    // The VRR limit always waits for the screen, so frames can't tear past it.
    const bool vrr_fifo = settings.graphics.frame_rate_limit.mode == nightcap::config::FrameRateLimit::Mode::kVrr &&
                          any_screen_can_do_vrr();
    nightcap::graphics::SetPresentModePolicy(nightcap::graphics::ResolvePresentModePolicy(
        vrr_fifo ? nightcap::config::PresentMode::kFifo : settings.graphics.present_mode, settings.graphics.vsync));
    *headless = *headless || settings.runtime.headless;
    nightcap::run::choose_renderer(environment, settings.graphics.renderer);
    setenv(nightcap::instance::kInstanceDirVariable, dir->path().c_str(), 1);

    // A new Studio can't finish an old sign-in, and quits at once if it has the old one's process ID, as in a sandbox.
    const bool opens_link = !link.empty() && !(studio && nightcap::instance::is_studio_sign_in_link(link));
    std::shared_ptr<nightcap::instance::Channel> channel;
    std::optional<nightcap::instance::InstanceLock> front;
    if (studio && !canary) {
        nightcap::instance::remove_old_sign_ins(*dir);
        // A Studio that is closing may let go of its own lock just before this one.
        auto taken = nightcap::instance::InstanceLock::acquire_within(studio_front_path(*dir), std::chrono::seconds(1));
        if (taken) front = std::move(*taken);
    }
    if (!canary) {
        nightcap::instance::ChannelOptions channel_options;
        if (studio) channel_options = studio_channel_options();
        channel_options.on_quit = quit_app;
        channel_options.on_restart = restart_self;
        auto started = nightcap::instance::Channel::start(*dir, std::move(channel_options),
                                                          opens_link ? std::optional<std::string>(link) : std::nullopt);
        if (started) {
            channel = std::move(*started);
            g_channel = channel;
        } else {
            std::fprintf(stderr, "[nightcap] links opened later will not reach this session: %s\n",
                         started.error().message.c_str());
        }
    }
    if (!channel && opens_link) g_unbrokered_links.push_back(link);

    const std::filesystem::path data_lock_path = nightcap::runtime::RobloxDataLockPath(paths);
    nightcap::Result<std::optional<nightcap::runtime::RobloxDataLock>> data_lock{std::nullopt};
    if (!studio) {
        data_lock = nightcap::runtime::AcquireRobloxDataLock(data_lock_path, std::chrono::milliseconds(0));
        if (data_lock && !data_lock->has_value()) {
            std::fputs("[nightcap] waiting for the Roblox cache clear to finish\n", stderr);
            data_lock = nightcap::runtime::AcquireRobloxDataLock(data_lock_path, std::chrono::seconds(30));
        }
    }
    if (!studio && (!data_lock || !data_lock->has_value())) {
        std::fprintf(stderr, "nightcap: Roblox data is in use%s\n",
                     data_lock ? " by another Nightcap or a cache clear" : (": " + data_lock.error().message).c_str());
        (void)nightcap::desktop::ShowFailureDialog(environment,
                                                   "Nightcap could not start because another Nightcap is using its "
                                                   "Roblox data, or its cache is being cleared.");
        return std::nullopt;
    }

    const bool opengl_by_flag = !studio && !*headless && nightcap::run::follow_opengl_flag(environment, paths);
    nightcap::diagnostics::SessionLogOptions log_options{self_program()};
    // Studio's are apart, so its sessions never push the Player's out.
    if (studio) log_options.logs_root = paths.state_root() / "studio" / "logs";
    log_options.outlives_us = studio;
    auto log = nightcap::diagnostics::SessionLog::Start(environment, paths, log_options);
    if (opengl_by_flag) std::fputs("[nightcap] FFlagDebugGraphicsPreferOpenGL is on: drawing with OpenGL\n", stderr);
    if (!*headless) nightcap::run::fall_back_to_opengl(environment);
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
    return Session{std::move(*lock),    std::move(*data_lock),  std::move(log),     std::move(front),
                   std::move(settings), std::move(launch.file), std::move(channel), {}};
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

// The files "System cursor" stands in for; call after every overlay so each is read as the client will read it.
void know_stock_cursors(const std::filesystem::path& bundle) {
    const std::filesystem::path resources = bundle / "Contents/Resources";
    int known = 0;
    for (const char* root : {"content/textures", "ExtraContent/textures", "PlatformContent/pc/textures"}) {
        for (const char* folder : {"", "Cursors/KeyboardMouse/"}) {
            const std::filesystem::path stock = resources / root / folder;
            for (const char* name : {"ArrowCursor.png", "ArrowFarCursor.png"}) {
                known += nightcap::darwin::appkit::add_stock_cursor(stock / name, false) ? 1 : 0;
            }
            known += nightcap::darwin::appkit::add_stock_cursor(stock / "IBeamCursor.png", true) ? 1 : 0;
        }
    }
    std::fprintf(stderr, "[nightcap] system cursor: %d standard cursor files known\n", known);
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
    if (done->change != desktop::AppMenuChange::kNone)
        nightcap::instance::refresh_app_cache(places.entry.parent_path());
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
                                   "in Settings > Launcher.",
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
    if (updated->change != desktop::AppMenuChange::kNone)
        nightcap::instance::refresh_app_cache(places.entry.parent_path());
    switch (updated->change) {
    case desktop::AppMenuChange::kAdded: std::fprintf(stderr, "[appimage] added to the app menu\n"); break;
    case desktop::AppMenuChange::kUpdated:
        std::fprintf(stderr, "[appimage] app menu entry now opens %s\n", appimage.c_str());
        break;
    case desktop::AppMenuChange::kRemoved: std::fprintf(stderr, "[appimage] removed the app menu entry\n"); break;
    case desktop::AppMenuChange::kNone: break;
    }
}

// Starts SDL; 0 when the rate is unknown.
double primary_screen_hz() {
#ifdef NIGHTCAP_HAS_SDL
    if (const auto started = nightcap::platform::StartSdlApplication(); !started) {
        std::fprintf(stderr, "[nightcap] frame-rate cap: %s\n", started.error().message.c_str());
        return 0;
    }
    const double hz = nightcap::platform::QuerySdlDisplayRefreshCapabilities(SDL_GetPrimaryDisplay()).current_hz;
    std::fprintf(stderr, "[nightcap] frame-rate cap: the primary screen runs at %.2f Hz\n", hz);
    return hz;
#else
    return 0;
#endif
}

// The client reads its FFlags and assets from its bundle; Nightcap's are laid
// over them there, so the installed client stays as the updater left it.
bool prepare_client_files(const nightcap::runtime::Environment& environment, const nightcap::runtime::Paths& paths,
                          const Session& session, const std::filesystem::path& bundle, bool headless) {
    const nightcap::config::Settings& settings = session.settings;
    const std::filesystem::path fflags = paths.config_root() / "fflags.json";
    const nightcap::config::ClientSettingsJson built = nightcap::config::BuildClientSettings(fflags);
    std::string error = built.error;
    const bool high_dpi = settings.window.high_dpi && !headless && !session.vr;
    std::string json = nightcap::run::AddLaunchFlags(built.json, high_dpi);
#ifdef NIGHTCAP_HAS_VR
    if (session.vr) {
        json = nightcap::run::AddVrFlags(json, settings.vr.spatial_toolbar);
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
    if (const auto ca_bundle = roblox_ca_bundle(settings, paths)) {
        nightcap::darwin::overlay_file(bundle / "Contents/Resources/ssl/cacert.pem", *ca_bundle);
    }
    if (built.from_file > 0) std::fprintf(stderr, "[nightcap] %zu FFlags from %s\n", built.from_file, fflags.c_str());

    const nightcap::perf::FrameRate rate = nightcap::config::ToFrameRate(settings.graphics.frame_rate_limit);
    double display_hz = 0;
#ifdef NIGHTCAP_HAS_SDL
    const bool vrr = rate.mode == nightcap::perf::FrameRate::Mode::kVrr;
    const bool vrr_screen = vrr && any_screen_can_do_vrr();
    if (vrr && !vrr_screen)
        std::fprintf(stderr, "[nightcap] frame-rate cap: VRR is set, but no connected screen supports it\n");
    // The client reads its cap before it opens a window, so SDL has to start here.
    if ((rate.mode == nightcap::perf::FrameRate::Mode::kDisplay || vrr_screen) && !headless)
        display_hz = primary_screen_hz();
#endif
    if (const std::optional<int> cap = nightcap::perf::saved_settings_cap(rate, display_hz)) {
        if (const auto written =
                nightcap::perf::write_saved_settings_cap(nightcap::runtime::RobloxDataRoot(paths), *cap);
            !written) {
            std::fprintf(stderr, "[nightcap] frame-rate cap: %s\n", written.error().message.c_str());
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
    // An empty folder would only add a failed lookup to every file the client opens.
    if (std::error_code empty_error;
        settings.assets.overlay && !std::filesystem::is_empty(paths.asset_overlay_dir(), empty_error) && !empty_error) {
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
    const std::vector<nightcap::settings::ReplacementOverlay> replaced = nightcap::settings::HoldReplacementOverlays(
        nightcap::settings::PlanReplacementOverlays(paths.replacements_dir(), bundle / "Contents/Resources"));
    for (const auto& [guest, host] : replaced) nightcap::darwin::overlay_file(guest, host);
    if (!replaced.empty()) std::fprintf(stderr, "[nightcap] your cursors and sounds: %zu files\n", replaced.size());
    know_stock_cursors(bundle);
    nightcap::darwin::appkit::set_system_cursors(settings.input.system_cursor);
    nightcap::darwin::appkit::set_anti_afk(settings.input.anti_afk);
    nightcap::darwin::set_inert_ads(settings.runtime.do_not_disturb);
#ifdef NIGHTCAP_HAS_TEXTURE_OVERRIDES
    const std::optional<std::string> dump = environment.Get("NIGHTCAP_TEXTURE_DUMP_DIR");
    nightcap::graphics::TextureOverrideOptions override_options;
    override_options.watch = true;
    auto overrides = std::make_shared<nightcap::graphics::TextureOverrides>(
        settings.assets.texture_overrides ? paths.texture_override_dir().string() : std::string(),
        dump.value_or(std::string()), override_options);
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
    // Payloads unpacked before programs kept their execute bits; Crashpad checks for them.
    if (!executable.empty()) nightcap::runtime::MarkMachOPrograms(executable.parent_path());
    if (executable.empty()) {
        std::fprintf(stderr, "nightcap: no Roblox client is installed%s\n",
                     *updated ? "" : ", and nightcap-updater was not found to install one");
    }
    return executable;
}

// The launcher and nightcap-updater update Studio; a start never does.
std::filesystem::path installed_studio(const nightcap::runtime::Paths& paths) {
    std::filesystem::path executable = nightcap::update::active_studio_executable(paths);
    if (executable.empty()) {
        std::fputs(
            "nightcap: Roblox Studio isn't installed; install it from the launcher or with "
            "nightcap-updater update --product studio\n",
            stderr);
    } else {
        nightcap::runtime::MarkMachOPrograms(executable.parent_path());
    }
    return executable;
}

std::filesystem::path installed_system_root() {
    const char* root = std::getenv("NIGHTCAP_SYSTEM_ROOT");
    if (root != nullptr && root[0] != '\0') return root;
    const std::filesystem::path installed_root = nightcap::runtime::InstalledSystemRoot();
    return installed_root.empty() ? std::filesystem::path(NIGHTCAP_DEFAULT_SYSTEM_ROOT) : installed_root;
}
#endif

pid_t g_wrapper = -1;

void forward_to_wrapper(int sig) {
    if (g_wrapper > 0) ::kill(g_wrapper, sig);
}

std::vector<char*> c_strings(std::vector<std::string>& strings) {
    std::vector<char*> pointers;
    for (std::string& text : strings) pointers.push_back(text.data());
    pointers.push_back(nullptr);
    return pointers;
}

// What `program --version` prints on either stream; empty if it fails or takes over a second.
std::string version_output(const std::string& program) {
    int ends[2];
    if (::pipe2(ends, O_CLOEXEC) != 0) return {};
    const pid_t child = ::fork();
    if (child < 0) {
        ::close(ends[0]);
        ::close(ends[1]);
        return {};
    }
    if (child == 0) {
        ::dup2(ends[1], STDOUT_FILENO);
        ::dup2(ends[1], STDERR_FILENO);
        if (const int none = ::open("/dev/null", O_RDONLY); none >= 0) ::dup2(none, STDIN_FILENO);
        ::execl(program.c_str(), program.c_str(), "--version", static_cast<char*>(nullptr));
        ::_exit(127);
    }
    ::close(ends[1]);
    std::string out;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    bool done = false;
    while (!done && out.size() < 4096) {
        const auto left =
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
        if (left.count() <= 0) break;
        pollfd readable{ends[0], POLLIN, 0};
        const int ready = ::poll(&readable, 1, static_cast<int>(left.count()));
        if (ready < 0 && errno == EINTR) continue;
        if (ready <= 0) break;
        char buffer[512];
        const ssize_t got = ::read(ends[0], buffer, sizeof buffer);
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) {
            done = true;
        } else {
            out.append(buffer, static_cast<std::size_t>(got));
        }
    }
    ::close(ends[0]);
    if (!done) ::kill(child, SIGKILL);
    while (::waitpid(child, nullptr, 0) < 0 && errno == EINTR) {
    }
    return done ? out : std::string();
}

// Starts this process again where a proxy on this computer is set but wasn't in the environment it started with.
// Local proxy tools read that one, and some kill and relaunch a game without it.
void restart_with_local_proxy(const nightcap::runtime::ProcessEnvironment& environment,
                              const nightcap::runtime::Paths& paths, char** argv) {
    if (g_launch_wrapped || game_running(paths)) return;
    const nightcap::config::LoadResult config = nightcap::config::Load(environment, paths.config_file());
    if (!config || config.settings.network.use_system_proxy) return;
    std::vector<std::string> started;
    std::ifstream file("/proc/self/environ", std::ios::binary);
    for (std::string entry; std::getline(file, entry, '\0');) started.push_back(std::move(entry));
    if (started.empty() ||
        !nightcap::network::add_local_proxy(nightcap::config::EffectiveProxy(config.settings), started)) {
        return;
    }
    const std::string self = self_program();
    std::vector<char*> envp = c_strings(started);
    std::fflush(nullptr);
    // Not replace_process: an AppImage stays mounted through a descriptor that one closes.
    ::execve(self.c_str(), argv, envp.data());
    std::fprintf(stderr, "[nightcap] cannot start again with the proxy: %s\n", std::strerror(errno));
}

// Starts the game again through launch.wrapper and with launch.environment. Returns this process's exit status when it
// did; nullopt starts the game here.
std::optional<int> run_launch_options(const nightcap::runtime::ProcessEnvironment& environment,
                                      const nightcap::runtime::Paths& paths, int argc, char** argv) {
    namespace rt = nightcap::runtime;
    // A running game takes this start's link, so nothing new starts.
    if (g_launch_wrapped || game_running(paths)) return std::nullopt;
    const nightcap::config::LoadResult config = nightcap::config::Load(environment, paths.config_file());
    if (!config) return std::nullopt;
    const nightcap::config::LaunchSettings& launch = config.settings.launch;
    std::vector<std::string> problems;
    const std::vector<rt::LaunchVariable> variables =
        rt::ParseLaunchVariables(launch.environment.value_or(""), &problems);
    for (const std::string& problem : problems) {
        std::fprintf(stderr, "[nightcap] launch.environment: %s, so it is left out\n", problem.c_str());
    }
    const char* search_path = std::getenv("PATH");
    const std::string self = self_program();
    const std::vector<std::string> arguments(argv + 1, argv + argc);
    const std::string encoded = arguments.empty() ? std::string() : rt::EncodePendingJoin(arguments);
    std::vector<std::string> command{self};
    // Arguments the variable can't carry stay on the command line.
    if (!arguments.empty() && encoded.empty()) command.insert(command.end(), arguments.begin(), arguments.end());
    std::vector<std::string> wrapped;
    std::string program;
    if (!launch.wrapper.empty()) {
        const auto words = rt::SplitCommandLine(launch.wrapper);
        if (!words) {
            std::fprintf(stderr, "[nightcap] launch.wrapper is left out: %s\n", words.error().c_str());
        } else if (!words->empty()) {
            std::vector<std::string> wrapper = *words;
            // gamescope 3.17.3 shows the cursor a Wayland client sets, so the game runs there with it held in place.
            if (const std::string gamescope = rt::GamescopeProgram(wrapper); !gamescope.empty()) {
                const std::string found = rt::FindProgram(gamescope, search_path != nullptr ? search_path : "");
                if (!found.empty() && rt::GamescopeShowsWaylandCursors(version_output(found))) {
                    std::vector<std::string> cursor = rt::WithGamescopeWaylandCursor(wrapper);
                    if (cursor != wrapper) {
                        std::fputs(
                            "[nightcap] gamescope 3.17.3 or newer, so it gets --expose-wayland --force-grab-cursor "
                            "--hide-cursor-delay where missing\n",
                            stderr);
                        wrapper = std::move(cursor);
                    }
                }
            }
            wrapped = rt::WrapCommand(wrapper, command);
            program = rt::FindProgram(wrapped.front(), search_path != nullptr ? search_path : "");
            if (program.empty()) {
                std::fprintf(stderr, "[nightcap] launch.wrapper is left out: %s is not installed\n",
                             wrapped.front().c_str());
                wrapped.clear();
            }
        }
    }
    const bool through_wrapper = !wrapped.empty();
    if (!through_wrapper && std::ranges::none_of(variables, &rt::LaunchVariable::enabled)) return std::nullopt;
    // Variables alone still start a child, so a restart begins again from this process's own environment.
    if (!through_wrapper) {
        wrapped = command;
        program = self;
    }

    std::vector<std::string> env;
    for (char** entry = environ; entry != nullptr && *entry != nullptr; ++entry) env.emplace_back(*entry);
    const auto set = [&env](std::string_view name, std::string_view value) {
        std::erase_if(env, [name](const std::string& entry) {
            return entry.size() > name.size() && entry.starts_with(name) && entry[name.size()] == '=';
        });
        env.push_back(std::string(name) + '=' + std::string(value));
    };
    for (const rt::LaunchVariable& variable : variables) {
        if (variable.enabled) set(variable.name, variable.value);
    }
    set(rt::kLaunchWrappedVariable, "1");

    int ends[2];
    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends) != 0) {
        std::fprintf(stderr, "[nightcap] cannot apply the launch options: %s\n", std::strerror(errno));
        return std::nullopt;
    }
    set(rt::kLaunchSupervisorVariable, std::to_string(ends[1]));
    if (!encoded.empty()) set(rt::kLaunchArgumentsVariable, encoded);
    if (through_wrapper) std::fprintf(stderr, "[nightcap] starting through %s\n", rt::JoinCommandLine(wrapped).c_str());
    std::fflush(nullptr);
    std::vector<char*> child_argv = c_strings(wrapped);
    std::vector<char*> child_env = c_strings(env);
    g_wrapper = ::fork();
    if (g_wrapper < 0) {
        std::fprintf(stderr, "[nightcap] cannot apply the launch options: %s\n", std::strerror(errno));
        ::close(ends[0]);
        ::close(ends[1]);
        return std::nullopt;
    }
    if (g_wrapper == 0) {
        ::fcntl(ends[1], F_SETFD, 0);
        ::execve(program.c_str(), child_argv.data(), child_env.data());
        ::_exit(127);
    }
    ::close(ends[1]);
    // The terminal sends its own SIGINT and SIGHUP to the wrapper.
    ::signal(SIGTERM, forward_to_wrapper);
    ::signal(SIGINT, SIG_IGN);
    ::signal(SIGHUP, SIG_IGN);
    int status = 0;
    while (::waitpid(g_wrapper, &status, 0) < 0 && errno == EINTR) {
    }
    for (const int sig : {SIGTERM, SIGINT, SIGHUP}) ::signal(sig, SIG_DFL);
    ::fcntl(ends[0], F_SETFL, O_NONBLOCK);
    std::string received;
    char buffer[4096];
    for (ssize_t n; (n = ::read(ends[0], buffer, sizeof buffer)) > 0 || (n < 0 && errno == EINTR);) {
        if (n > 0) received.append(buffer, static_cast<std::size_t>(n));
    }
    ::close(ends[0]);
    const std::size_t last_end = received.rfind('\0');
    if (last_end != std::string::npos) {
        const std::size_t start = received.rfind('\0', last_end == 0 ? 0 : last_end - 1);
        const std::size_t first = last_end == 0 || start == std::string::npos ? 0 : start + 1;
        std::vector<std::string> restart{self};
        for (std::string& argument :
             rt::DecodePendingJoin(std::string_view(received).substr(first, last_end - first))) {
            restart.push_back(std::move(argument));
        }
        std::fputs("[nightcap] restarting with the launch options\n", stderr);
        std::fflush(nullptr);
        const nightcap::Result<void> replaced = nightcap::instance::replace_process({self, std::move(restart), {}, {}});
        std::fprintf(stderr, "[nightcap] cannot restart: %s\n", replaced.error().message.c_str());
        return 1;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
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
    if (!command.place.empty()) g_this_launch.arguments.pop_back();
    // Only Nightcap's own: a program's arguments may hold the same words.
    if (command.place_id > 0) {
        for (const char* option : {"--place-id", "--universe-id"}) {
            const auto found = std::ranges::find(g_this_launch.arguments, option);
            if (found != g_this_launch.arguments.end()) g_this_launch.arguments.erase(found, found + 2);
        }
    }
    // A restart drops the link; without --play the bare command would open the launcher.
    if (g_this_launch.arguments.size() == 1) g_this_launch.arguments.emplace_back(studio ? "--studio" : "--play");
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
    ExitReport exit_report;
    Performance performance;
    GameWatch game_watch;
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
        session->support_watch = start_support_watch(session->log, headless);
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

    if (studio) g_studio_executable = std::filesystem::absolute(executable).string();

    std::vector<std::string> runner{self_program(), "--child"};
    if (options.unbound_calls_return_zero) runner.push_back("--continue");
    if (headless) runner.push_back("--headless");
    if (options.system_root) {
        runner.push_back("--system-root");
        runner.push_back(std::filesystem::absolute(*options.system_root).string());
    }
    nightcap::darwin::set_spawn_runner(std::move(runner));
    if (const auto dir = nightcap::instance::InstanceDir::from_environment()) {
        nightcap::darwin::set_mach_session(dir->sockets(), child);
    }

    use_roblox_temporary_directory(paths, studio, child);
    options.unbound_data = [](std::string_view symbol) { return nightcap::darwin::missing_class_address(symbol); };
    if (studio) options.replacements = nightcap::darwin::appkit::studio_replacements();
    nightcap::darwin::attach_thread();
    nightcap::darwin::AudioDevices audio;
    if (studio) {
        // Studio opens another place in a copy of itself, which reads no settings.
        constexpr const char* kMacTitleBar = "NIGHTCAP_STUDIO_MAC_TITLE_BAR";
        constexpr const char* kTitleButtons = "NIGHTCAP_STUDIO_TITLE_BUTTONS";
        if (session) {
            const nightcap::config::StudioSettings& chosen = session->settings.studio;
            ::setenv(kMacTitleBar, chosen.mac_title_bar ? "1" : "0", 1);
            ::setenv(kTitleButtons, chosen.title_buttons == nightcap::config::TitleButtons::kRight ? "right" : "left",
                     1);
        }
        const auto is = [](const char* name, std::string_view value) {
            const char* const held = std::getenv(name);
            return held != nullptr && held == value;
        };
        if (is(kMacTitleBar, "1")) nightcap::darwin::appkit::use_mac_title_bar(is(kTitleButtons, "right"));
    }
    if (session) audio = {session->settings.audio.output_device, session->settings.audio.input_device};
    nightcap::darwin::start_audio(audio);
    // Never destroyed: exit handlers and threads of the client still run its code after main returns.
    nightcap::loader::Linker& linker = *new nightcap::loader::Linker(options);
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
    linker.add_host_library(nightcap::darwin::make_cfnetwork());
    linker.add_host_library(nightcap::darwin::make_diskarbitration());
    linker.add_host_library(nightcap::darwin::make_gss());
    linker.add_host_library(nightcap::darwin::make_imageio());
    linker.add_host_library(nightcap::darwin::make_libxml2());
    linker.add_host_library(nightcap::darwin::make_corefoundation());
    linker.add_host_library(nightcap::darwin::make_appkit());
    linker.add_host_library(nightcap::darwin::make_quartzcore());
    linker.add_host_library(nightcap::darwin::make_carbon());
    linker.add_host_library(nightcap::darwin::make_applicationservices());
    linker.add_host_library(nightcap::darwin::make_coregraphics());
    linker.add_host_library(nightcap::darwin::make_colorsync());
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
    linker.add_host_library(nightcap::darwin::make_audiounit());
    linker.add_host_library(nightcap::darwin::make_corevideo());
    linker.add_host_library(nightcap::darwin::make_iosurface());
    linker.add_host_library(nightcap::darwin::make_coremedia());
    linker.add_host_library(nightcap::darwin::make_videotoolbox());
    linker.add_host_library(nightcap::darwin::make_opengl());
    linker.add_host_library(nightcap::darwin::make_systemconfiguration());
    linker.add_host_library(nightcap::darwin::make_network());
    linker.add_host_library(nightcap::darwin::make_uniformtypeidentifiers());
    linker.add_host_library(nightcap::darwin::make_coreservices());
    linker.add_host_library(nightcap::darwin::make_libbsm());
    linker.add_host_library(nightcap::darwin::make_libz());
    linker.add_host_library(nightcap::darwin::make_libresolv());
    linker.add_host_library(nightcap::darwin::make_libiconv());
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
    install_crash_report();
    install_quit_signals();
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
    if (session || studio) {
        if (!headless) g_alert_dialogs = nightcap::desktop::DialogHelper::Find(environment);
        if (g_alert_dialogs) {
            nightcap::darwin::set_alert_handler(ask_alert);
            nightcap::darwin::set_color_handler(ask_color);
            nightcap::darwin::set_file_window_handler(ask_files);
        }
    }
#ifdef NIGHTCAP_HAS_DESKTOP_GIO
    if ((session || studio) && !headless) {
        nightcap::darwin::set_notification_handler(nightcap::desktop::ShowDesktopNotification);
        nightcap::darwin::set_browser_handler(studio ? open_for_studio : nightcap::desktop::OpenInDesktopBrowser);
        if (studio && nightcap::instance::is_studio_sign_in_link(link)) say_sign_in_ended();
        if (studio) nightcap::darwin::set_file_handler(hand_file_to_desktop);
    }
#endif
    if (session && !studio && !prepare_client_files(environment, paths, *session, bundle, headless)) return 1;
    if (studio) {
        const std::filesystem::path file = studio_mcp_launcher(paths);
        if (const auto launcher = nightcap::run::StudioMcpLauncherPath(file)) {
            nightcap::darwin::set_helper_launcher(*launcher);
            nightcap::darwin::overlay_file(*launcher, file);
        }
    }
    const std::filesystem::path studio_flags = paths.state_root() / "studio" / "ClientAppSettings.json";
    const std::filesystem::path studio_flags_seen = bundle / "Contents/MacOS/ClientSettings/ClientAppSettings.json";
    // Studio opens another place in a copy of itself, which takes the flags its first process wrote.
    if (studio && child) nightcap::darwin::overlay_file(studio_flags_seen, studio_flags);
    if (session && studio) {
        const nightcap::runtime::TextRead saved_settings =
            nightcap::runtime::ReadTextFile(std::filesystem::path(nightcap::darwin::home_directory()) /
                                                "Library/Roblox/GlobalBasicSettings_13_Studio.xml",
                                            true, 1 << 20);
        std::optional<long long> saved_cap;
        if (saved_settings) saved_cap = nightcap::perf::ParseSavedGraphics(saved_settings.text).frame_rate_cap;
        const double hz = headless ? 0 : primary_screen_hz();
        const std::optional<int> chosen = nightcap::perf::saved_settings_cap(
            nightcap::config::ToFrameRate(session->settings.studio.frame_rate_limit), hz);
        const std::string flags =
            nightcap::run::StudioLaunchFlags(hz, saved_cap, chosen, session->settings.studio.mac_title_bar);
        std::string error;
        if (nightcap::config::WriteClientSettingsFile(studio_flags, flags, &error)) {
            nightcap::darwin::overlay_file(studio_flags_seen, studio_flags);
        } else {
            std::fprintf(stderr, "nightcap: Studio FFlags: %s\n", error.c_str());
        }
    }
    if (session && !studio) {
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
        // Metal makes the 3D world's render targets at the chosen scale; the client never sees it.
        const bool upscaling = metal;
        if (upscaling) {
            nightcap::darwin::set_metal_render_scale(graphics.render_scale,
                                                     bundle / "Contents/Resources/shaders/shaders_metal_osx.pack");
        }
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
            nightcap::darwin::set_metal_scene_upscaling(upscaling, kind, [] {
                nightcap::darwin::set_metal_render_scale(100);
                nightcap::darwin::appkit::refit_windows();
            });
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
    if (session && !studio) watch_game(session->settings, paths, bundle, headless, game_watch);
    if (session && !studio) {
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
    if (studio && !child && session) {
        g_first_studio = {::getpid(), &*session};
        nightcap::darwin::set_exit_observer([](int status) {
            on_client_exit(status);
            host_other_studios();
        });
    }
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
    host_other_studios();
    exit_report.status = status;
    return status;
}
