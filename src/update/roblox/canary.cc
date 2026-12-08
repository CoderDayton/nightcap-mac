// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "update/roblox/canary.h"

#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdlib>
#include <thread>

extern char** environ;

namespace nightcap::update {
namespace {

constexpr std::uint64_t kLogReadLimit = 64 * kMiB;
constexpr std::size_t kChunkBytes = 256 * 1024;
// Long enough to hold a whole line of missing pattern names across reads.
constexpr std::size_t kCarryBytes = 512;
constexpr std::uint64_t kMinimumSwapBuffers = 20;

constexpr std::array<std::string_view, 5> kMarkers = {
    "[nightcap] patch 'inert crash reporter' applied", "[nightcap] patch 'no client self-update' applied",
    "[window] first Roblox frame presented",           "[window] automatic exit requested",
    "[nightcap] every client pattern found",
};
constexpr std::string_view kMissingPatterns = "[nightcap] client patterns missing: ";
constexpr std::string_view kSwapPrefix = "[window] SwapBuffers #";
constexpr std::string_view kSignalText = "nightcap: signal ";

constexpr const char* kInherited[] = {
    "DISPLAY",
    "WAYLAND_DISPLAY",
    "XDG_RUNTIME_DIR",
    "XDG_SESSION_TYPE",
    "SDL_VIDEO_DRIVER",
    "SDL_VIDEODRIVER",
    "DBUS_SESSION_BUS_ADDRESS",
    "PULSE_SERVER",
    "PIPEWIRE_REMOTE",
    "XAUTHORITY",
    "LANG",
    "LANGUAGE",
    "TZ",
    "USER",
    "LOGNAME",
    "VK_DRIVER_FILES",
    "VK_ICD_FILENAMES",
    "MESA_LOADER_DRIVER_OVERRIDE",
    "LIBGL_ALWAYS_SOFTWARE",
    "LIBGL_DRIVERS_PATH",
    "GALLIUM_DRIVER",
    "__EGL_VENDOR_LIBRARY_FILENAMES",
    "DRI_PRIME",
    "__NV_PRIME_RENDER_OFFLOAD",
    "__VK_LAYER_NV_optimus",
    "__GLX_VENDOR_LIBRARY_NAME",
    "LD_LIBRARY_PATH",
    "NIGHTCAP_WEBVIEW_HELPER",
    "NIGHTCAP_CA_BUNDLE",
    "GDK_PIXBUF_MODULE_FILE",
    "XDG_DATA_DIRS",
    "GSETTINGS_SCHEMA_DIR",
    "GIO_EXTRA_MODULES",
    "GTK_PATH",
    "http_proxy",
    "https_proxy",
    "all_proxy",
    "no_proxy",
    "NO_PROXY",
    "NIGHTCAP_METAL"};

struct Scan {
    std::array<bool, kMarkers.size()> seen{};
    std::string missing_patterns;
    std::uint64_t exit_request_position = 0;
    bool has_signal = false;
    std::uint64_t signal_position = 0;
    std::uint64_t max_swap = 0;
};

void ScanBuffer(std::string_view buffer, std::uint64_t base, bool at_end, Scan* scan) {
    for (std::size_t i = 0; i < kMarkers.size(); ++i) {
        const std::size_t at = buffer.find(kMarkers[i]);
        if (at == std::string_view::npos) continue;
        if (i == 3 && (!scan->seen[3] || base + at < scan->exit_request_position))
            scan->exit_request_position = base + at;
        scan->seen[i] = true;
    }
    if (const std::size_t at = buffer.find(kMissingPatterns);
        at != std::string_view::npos && scan->missing_patterns.empty()) {
        const std::size_t from = at + kMissingPatterns.size();
        const std::size_t end = buffer.find('\n', from);
        if (end != std::string_view::npos || at_end) {
            scan->missing_patterns = std::string(buffer.substr(from, end == std::string_view::npos ? end : end - from));
        }
    }
    const std::size_t signal = buffer.find(kSignalText);
    if (signal != std::string_view::npos && (!scan->has_signal || base + signal < scan->signal_position)) {
        scan->has_signal = true;
        scan->signal_position = base + signal;
    }
    std::size_t from = 0;
    while ((from = buffer.find(kSwapPrefix, from)) != std::string_view::npos) {
        std::size_t digits = from + kSwapPrefix.size();
        std::uint64_t value = 0;
        std::size_t count = 0;
        while (digits < buffer.size() && buffer[digits] >= '0' && buffer[digits] <= '9' && count < 18) {
            value = value * 10 + static_cast<std::uint64_t>(buffer[digits] - '0');
            ++digits;
            ++count;
        }
        if ((digits < buffer.size() || at_end) && count > 0) scan->max_swap = std::max(scan->max_swap, value);
        from += kSwapPrefix.size();
    }
}

std::string MissingMarker(const Scan& scan) {
    if (!scan.missing_patterns.empty()) {
        return "Nightcap's patches don't find their code in this Roblox: " + scan.missing_patterns;
    }
    for (std::size_t i = 0; i < kMarkers.size(); ++i) {
        if (!scan.seen[i]) return "readiness marker is missing: " + std::string(kMarkers[i]);
    }
    if (scan.max_swap < kMinimumSwapBuffers) {
        return "readiness marker is missing: " + std::string(kSwapPrefix) + "20 or later";
    }
    return {};
}

}  // namespace

Path CanaryLogDirectory(const Path& state_root) { return state_root / "logs" / "update-canary"; }

CanaryRunResult RunCanaryProcess(const CanarySpawn& spawn) {
    CanaryRunResult result;
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, spawn.log_path.c_str(), O_WRONLY | O_APPEND, 0600);
    posix_spawn_file_actions_adddup2(&actions, STDOUT_FILENO, STDERR_FILENO);
    std::vector<std::string> argv_storage = spawn.argv;
    std::vector<std::string> env_storage = spawn.environment;
    std::vector<char*> argv;
    std::vector<char*> envp;
    for (std::string& item : argv_storage) argv.push_back(item.data());
    argv.push_back(nullptr);
    for (std::string& item : env_storage) envp.push_back(item.data());
    envp.push_back(nullptr);
    pid_t child = -1;
    const int status = posix_spawn(&child, spawn.argv.front().c_str(), &actions, nullptr, argv.data(), envp.data());
    posix_spawn_file_actions_destroy(&actions);
    if (status != 0) {
        result.spawn_error = status;
        return result;
    }
    const auto deadline = std::chrono::steady_clock::now() + spawn.timeout;
    int wait_status = 0;
    bool terminated = false;
    std::chrono::steady_clock::time_point kill_at{};
    while (true) {
        const pid_t waited = waitpid(child, &wait_status, WNOHANG);
        if (waited == child) break;
        if (waited < 0 && errno != EINTR) {
            result.code = 1;
            return result;
        }
        const auto now = std::chrono::steady_clock::now();
        if (!terminated && now >= deadline) {
            result.timed_out = true;
            terminated = true;
            kill(child, SIGTERM);
            kill_at = now + std::chrono::seconds(5);
        } else if (terminated && now >= kill_at) {
            kill(child, SIGKILL);
            kill_at = now + std::chrono::hours(1);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if (WIFSIGNALED(wait_status)) {
        result.signaled = true;
        result.code = WTERMSIG(wait_status);
    } else {
        result.code = WEXITSTATUS(wait_status);
    }
    return result;
}

std::vector<std::string> CanaryEnvironment(const EnvironmentReader& reader, const Path& isolated_root) {
    std::vector<std::string> environment;
    for (const char* name : kInherited) {
        const auto value = reader(name);
        if (value) environment.push_back(std::string(name) + "=" + *value);
    }
    const auto add = [&](const std::string& name, const std::string& value) {
        environment.push_back(name + "=" + value);
    };
    add("HOME", (isolated_root / "home").string());
    add("XDG_DATA_HOME", (isolated_root / "data").string());
    add("XDG_CACHE_HOME", (isolated_root / "cache").string());
    add("XDG_STATE_HOME", (isolated_root / "state").string());
    add("XDG_CONFIG_HOME", (isolated_root / "config").string());
    add("NIGHTCAP_DATA_ROOT", (isolated_root / "data").string());
    add("NIGHTCAP_CACHE_ROOT", (isolated_root / "cache").string());
    add("NIGHTCAP_STATE_ROOT", (isolated_root / "state").string());
    add("NIGHTCAP_CONFIG_ROOT", (isolated_root / "config").string());
    add("PATH", "/usr/bin:/bin");
    add("NIGHTCAP_ISOLATED_CANARY", "1");
    add("NIGHTCAP_IGNORE_WINDOW_CLOSE", "1");
    add("NIGHTCAP_WINDOW_TRACE", "1");
    add("NIGHTCAP_AUTO_EXIT_AFTER_PRESENT_MS", "5000");
    return environment;
}

Result<LogVerdict> ScanReadinessLog(const Path& log) {
    const int fd = open(log.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return fail("cannot open the test launch log " + log.string() + ": " + StrError(errno));
    struct Closer {
        int fd;
        ~Closer() { close(fd); }
    } closer{fd};
    Scan scan;
    std::string buffer;
    std::vector<char> chunk(kChunkBytes);
    std::uint64_t consumed = 0;
    std::uint64_t base = 0;
    bool at_end = false;
    while (!at_end) {
        const ssize_t count = read(fd, chunk.data(), chunk.size());
        if (count < 0) {
            if (errno == EINTR) continue;
            return fail("cannot read the test launch log " + log.string() + ": " + StrError(errno));
        }
        at_end = count == 0 || consumed + static_cast<std::uint64_t>(count) >= kLogReadLimit;
        buffer.append(chunk.data(), static_cast<std::size_t>(count));
        consumed += static_cast<std::uint64_t>(count);
        ScanBuffer(buffer, base, at_end, &scan);
        if (buffer.size() > kCarryBytes) {
            base += buffer.size() - kCarryBytes;
            buffer.erase(0, buffer.size() - kCarryBytes);
        }
    }
    LogVerdict verdict;
    verdict.problem = MissingMarker(scan);
    verdict.all_markers = verdict.problem.empty();
    verdict.has_signal = scan.has_signal;
    verdict.signal_after_exit_request =
        scan.has_signal && scan.seen[3] && scan.signal_position > scan.exit_request_position;
    return verdict;
}

void PruneCanaryLogs(const Path& state_root, std::size_t keep) {
    std::error_code error;
    std::vector<std::pair<std::filesystem::file_time_type, Path>> logs;
    for (std::filesystem::directory_iterator it(CanaryLogDirectory(state_root), error), end; !error && it != end;
         it.increment(error)) {
        std::error_code entry_error;
        if (it->path().extension() == ".log" && it->is_regular_file(entry_error)) {
            logs.emplace_back(it->last_write_time(entry_error), it->path());
        }
    }
    std::sort(logs.begin(), logs.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (std::size_t i = keep; i < logs.size(); ++i) (void)unlink(logs[i].second.c_str());
}

CanaryOutcome RunReadinessLaunch(const CanaryConfig& config, const Path& executable) {
    CanaryOutcome outcome;
    const auto started = std::chrono::steady_clock::now();
    const auto finish = [&](CanaryKind kind, std::string reason) {
        outcome.kind = kind;
        outcome.reason = std::move(reason);
        outcome.elapsed =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
        return outcome;
    };
    const Path scratch = config.cache_root / "update";
    if (auto made = MakeDirectories(scratch, 0700); !made) return finish(CanaryKind::kFail, made.error().message);
    std::string pattern = (scratch / "canary-XXXXXX").string();
    if (mkdtemp(pattern.data()) == nullptr) {
        return finish(CanaryKind::kFail,
                      "cannot create the isolated test directory in " + scratch.string() + ": " + StrError(errno));
    }
    const Path isolated = pattern;
    struct Cleanup {
        const Path& path;
        ~Cleanup() {
            if (!Crashed()) (void)RemoveTreeWritable(path);
        }
    } cleanup{isolated};
    for (const char* name : {"home", "data", "cache", "state", "config"}) {
        if (auto made = MakeDirectories(isolated / name, 0700); !made)
            return finish(CanaryKind::kFail, made.error().message);
    }
    const Path log_dir = CanaryLogDirectory(config.state_root);
    if (auto made = MakeDirectories(log_dir, 0700); !made) return finish(CanaryKind::kFail, made.error().message);
    outcome.log_path =
        log_dir / ("launch-" + std::to_string(getpid()) + "-" + std::to_string(MonotonicNanoseconds()) + ".log");
    const int log_fd = open(outcome.log_path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (log_fd < 0) {
        return finish(CanaryKind::kFail,
                      "cannot create the test launch log " + outcome.log_path.string() + ": " + StrError(errno));
    }
    close(log_fd);

    CanarySpawn spawn;
    spawn.argv = {
        config.launcher.string(), "--continue", "--system-root", config.system_root.string(), executable.string()};
    EnvironmentReader reader = config.environment ? config.environment : [](std::string_view name) {
        const char* value = std::getenv(std::string(name).c_str());
        return value != nullptr ? std::optional<std::string>(value) : std::nullopt;
    };
    spawn.environment = CanaryEnvironment(reader, isolated);
    spawn.log_path = outcome.log_path;
    spawn.timeout = config.timeout;
    const CanaryRunResult run = config.runner ? config.runner(spawn) : RunCanaryProcess(spawn);

    if (run.spawn_error != 0) {
        const std::string reason = "cannot start the test launch: " + StrError(run.spawn_error);
        return finish(run.spawn_error == EAGAIN ? CanaryKind::kRetryLater : CanaryKind::kFail, reason);
    }
    if (run.timed_out) return finish(CanaryKind::kFail, "the test launch timed out");
    auto digest = Sha256File(outcome.log_path);
    if (digest) outcome.log_sha256 = *digest;
    auto verdict = ScanReadinessLog(outcome.log_path);
    if (!verdict) return finish(CanaryKind::kFail, verdict.error().message);
    const int status = run.signaled ? 128 + run.code : run.code;
    if (!run.signaled && run.code == 0) {
        if (verdict->has_signal)
            return finish(CanaryKind::kFail, "the test launch log shows a crash (nightcap: signal)");
        if (!verdict->all_markers) return finish(CanaryKind::kFail, verdict->problem);
        return finish(CanaryKind::kPass, {});
    }
    if (status == 128 + SIGSEGV && verdict->all_markers && verdict->signal_after_exit_request) {
        Log("  [update] the test launch exited with status " + std::to_string(status) +
            " during teardown after proving readiness");
        return finish(CanaryKind::kPass, {});
    }
    std::string reason = "the test launch exited with status " + std::to_string(status);
    if (!verdict->problem.empty()) reason += "; " + verdict->problem;
    return finish(CanaryKind::kFail, reason);
}

}  // namespace nightcap::update
