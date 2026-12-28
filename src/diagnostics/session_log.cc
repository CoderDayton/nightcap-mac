// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/diagnostics/session_log.h"

#include <fcntl.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <iostream>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "log_writer.h"
#include "process.h"
#include "nightcap/base/fd.h"
#include "nightcap/perf/host_hardware.h"
#include "nightcap/runtime/build_info.h"
#include "nightcap/runtime/env.h"
#include "nightcap/runtime/text_file.h"

extern char** environ;

namespace nightcap::diagnostics {
namespace {

namespace fs = std::filesystem;

constexpr auto kWriterGrace = std::chrono::seconds(2);

Result<std::pair<UniqueFd, UniqueFd>> spare_pipe() {
    int ends[2] = {-1, -1};
    if (::pipe2(ends, O_CLOEXEC) != 0) return fail(std::strerror(errno));
    const UniqueFd read_end(ends[0]);
    const UniqueFd write_end(ends[1]);
    NIGHTCAP_TRY(read_copy, SpareCopy(read_end.get()));
    NIGHTCAP_TRY(write_copy, SpareCopy(write_end.get()));
    return std::pair(std::move(read_copy), std::move(write_copy));
}

std::string local_time(std::chrono::system_clock::time_point when, const char* format) {
    const std::time_t seconds = std::chrono::system_clock::to_time_t(when);
    std::tm parts{};
    if (::localtime_r(&seconds, &parts) == nullptr) return {};
    char text[64];
    const std::size_t length = std::strftime(text, sizeof text, format, &parts);
    return std::string(text, length);
}

std::string iso_time(std::chrono::system_clock::time_point when) {
    std::string text = local_time(when, "%Y-%m-%dT%H:%M:%S%z");
    if (text.size() < 5) return "unknown";
    const std::size_t offset = text.size() - 5;
    if (text[offset] != '+' && text[offset] != '-') return "unknown";
    text.insert(text.size() - 2, ":");
    return text;
}

Result<std::pair<UniqueFd, fs::path>> create_log_file(const fs::path& sessions,
                                                      std::chrono::system_clock::time_point when) {
    const std::string stem = local_time(when, "%Y-%m-%d_%H-%M-%S");
    if (stem.empty()) return fail("cannot name the session log");
    for (int attempt = 1; attempt <= 999; ++attempt) {
        const std::string name = attempt == 1 ? stem + ".log" : stem + "-" + std::to_string(attempt) + ".log";
        const fs::path path = sessions / name;
        UniqueFd fd(::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, S_IRUSR | S_IWUSR));
        if (fd.get() >= 0) {
            (void)::fchmod(fd.get(), S_IRUSR | S_IWUSR);
            return std::pair(std::move(fd), path);
        }
        if (errno != EEXIST) return fail(runtime::ErrnoMessage("cannot create session log", errno));
    }
    return fail("too many Nightcap sessions started in the same second");
}

void prune_sessions(const fs::path& sessions, const fs::path& current) {
    struct Entry {
        fs::file_time_type modified;
        fs::path path;
    };
    std::vector<Entry> logs;
    std::error_code error;
    for (fs::directory_iterator it(sessions, error), end; !error && it != end; it.increment(error)) {
        std::error_code status_error;
        if (it->path().extension() != ".log" || !it->is_regular_file(status_error) || it->is_symlink(status_error)) {
            continue;
        }
        const fs::file_time_type modified = it->last_write_time(status_error);
        if (!status_error) logs.push_back({modified, it->path()});
    }
    std::sort(logs.begin(), logs.end(), [](const Entry& a, const Entry& b) {
        return a.modified != b.modified ? a.modified > b.modified : a.path.filename() > b.path.filename();
    });
    std::size_t kept = 0;
    for (const Entry& entry : logs) {
        if (entry.path == current || kept < kSessionLogsKept - 1) {
            if (entry.path != current) ++kept;
            continue;
        }
        std::error_code removed;
        fs::remove(entry.path, removed);
    }
}

std::string update_latest(const fs::path& logs, const fs::path& session) {
    const fs::path staging = logs / (".latest.log." + std::to_string(::getpid()));
    std::error_code error;
    fs::remove(staging, error);
    const fs::path relative = fs::path("sessions") / session.filename();
    if (::symlink(relative.c_str(), staging.c_str()) != 0 && ::link(session.c_str(), staging.c_str()) != 0) {
        return runtime::ErrnoMessage("cannot update latest.log", errno);
    }
    if (::rename(staging.c_str(), (logs / "latest.log").c_str()) != 0) {
        const int failed = errno;
        ::unlink(staging.c_str());
        return runtime::ErrnoMessage("cannot replace latest.log", failed);
    }
    return {};
}

}

namespace {

struct StartedWriter {
    pid_t pid = -1;
    UniqueFd stdout_write;
    UniqueFd stderr_write;
};

Result<StartedWriter> start_writer(const fs::path& writer, std::uint64_t cap, int original_stdout, int original_stderr,
                                   int file) {
    NIGHTCAP_TRY(out_pipe, spare_pipe());
    NIGHTCAP_TRY(err_pipe, spare_pipe());
    NIGHTCAP_TRY(file_copy, SpareCopy(file));
    SpawnActions actions;
    if (!actions.OpenNull(0, O_RDONLY) || !actions.Dup2(original_stdout, 1) || !actions.Dup2(original_stderr, 2) ||
        !actions.Dup2(out_pipe.first.get(), kWriterStdoutInFd) ||
        !actions.Dup2(err_pipe.first.get(), kWriterStderrInFd) || !actions.Dup2(file_copy.get(), kWriterFileFd) ||
        !actions.CloseFrom(kWriterFileFd + 1)) {
        return fail(std::strerror(ENOMEM));
    }
    std::string program = writer.string();
    std::string flag(kSessionLogWriterFlag);
    std::string cap_text = std::to_string(cap);
    char* argv[] = {program.data(), flag.data(), cap_text.data(), nullptr};
    std::vector<char*> envp = runtime::HelperEnvironment(environ);
    pid_t pid = -1;
    const DefaultSignals signals;
    if (const int spawned = ::posix_spawn(&pid, program.c_str(), actions.get(), signals.get(), argv, envp.data());
        spawned != 0) {
        return fail(std::strerror(spawned));
    }
    return StartedWriter{pid, std::move(out_pipe.second), std::move(err_pipe.second)};
}

std::string display_path(const fs::path& path, const fs::path& home) {
    if (path.empty()) return "unknown";
    const fs::path relative = path.lexically_relative(home);
    if (!home.empty() && home != "/" && !relative.empty() && *relative.begin() != "..") return "~/" + relative.string();
    return path.string();
}

fs::path self_executable() {
    std::error_code error;
    fs::path path = fs::read_symlink("/proc/self/exe", error);
    return error ? fs::path() : path;
}

std::string package_kind(const runtime::Environment& environment, const fs::path& executable) {
    if (environment.HasNonEmpty("FLATPAK_ID")) return "flatpak";
    if (environment.HasNonEmpty("APPIMAGE")) return "appimage";
    if (environment.HasNonEmpty("APPDIR")) return "portable";
    const std::string text = executable.string();
    for (const char* prefix : {"/usr/", "/opt/", "/app/"}) {
        if (text.starts_with(prefix)) return "system-install";
    }
    return "local-build";
}

std::string display_kind(const runtime::Environment& environment) {
    if (environment.HasNonEmpty("WAYLAND_DISPLAY")) return "wayland";
    if (environment.HasNonEmpty("DISPLAY")) return "x11";
    return "none";
}

}

SessionLog SessionLog::Start(const runtime::Environment& environment, const runtime::Paths& paths,
                             const SessionLogOptions& options) {
    SessionLog log;
    if (runtime::enabled(environment, "NIGHTCAP_DISABLE_SESSION_LOG")) return log;
    log.attempted_ = true;
    log.started_at_ = options.started_at;
    std::cout.flush();
    std::cerr.flush();
    std::fflush(nullptr);
    const fs::path logs = options.logs_root.empty() ? paths.logs_root() : options.logs_root;
    const fs::path sessions = logs / "sessions";
    for (const fs::path& directory : {logs, sessions}) {
        if (const Result<void> made = runtime::EnsurePrivateDirectory(directory); !made) {
            log.error_ = "cannot create session log directory: " + made.error().message;
            return log;
        }
    }
    if (options.writer.empty()) {
        log.error_ = "no session log writer";
        return log;
    }
    auto created = create_log_file(sessions, options.started_at);
    if (!created) {
        log.error_ = created.error().message;
        return log;
    }
    auto [file, path] = std::move(*created);
    const auto abandon = [&](std::string message) {
        ::unlink(path.c_str());
        log.error_ = std::move(message);
        return std::move(log);
    };
    auto original_stdout = SpareCopy(STDOUT_FILENO);
    auto original_stderr = SpareCopy(STDERR_FILENO);
    if (!original_stdout || !original_stderr) {
        return abandon("cannot prepare session log streams: " +
                       (original_stdout ? original_stderr.error().message : original_stdout.error().message));
    }
    auto writer =
        start_writer(options.writer, options.byte_cap, original_stdout->get(), original_stderr->get(), file.get());
    if (!writer) return abandon("cannot start session log writer: " + writer.error().message);
    if (::dup2(writer->stdout_write.get(), STDOUT_FILENO) < 0 ||
        ::dup2(writer->stderr_write.get(), STDERR_FILENO) < 0) {
        const int failed = errno;
        (void)::dup2(original_stdout->get(), STDOUT_FILENO);
        (void)::dup2(original_stderr->get(), STDERR_FILENO);
        writer->stdout_write = UniqueFd();
        writer->stderr_write = UniqueFd();
        (void)Reap(writer->pid, kWriterGrace);
        return abandon(runtime::ErrnoMessage("cannot activate session log streams", failed));
    }
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    log.active_ = true;
    log.path_ = path;
    log.latest_path_ = logs / "latest.log";
    log.original_stdout_ = original_stdout->release();
    log.original_stderr_ = original_stderr->release();
    log.writer_ = writer->pid;
    log.outlives_us_ = options.outlives_us;
    prune_sessions(sessions, path);
    log.warning_ = update_latest(logs, path);
    return log;
}

SessionLog::SessionLog(SessionLog&& other) noexcept { *this = std::move(other); }

SessionLog& SessionLog::operator=(SessionLog&& other) noexcept {
    if (this == &other) return *this;
    Stop();
    active_ = std::exchange(other.active_, false);
    attempted_ = std::exchange(other.attempted_, false);
    path_ = std::move(other.path_);
    latest_path_ = std::move(other.latest_path_);
    error_ = std::move(other.error_);
    warning_ = std::move(other.warning_);
    started_at_ = other.started_at_;
    original_stdout_ = std::exchange(other.original_stdout_, -1);
    original_stderr_ = std::exchange(other.original_stderr_, -1);
    writer_ = std::exchange(other.writer_, -1);
    outlives_us_ = other.outlives_us_;
    return *this;
}

SessionLog::~SessionLog() { Stop(); }

void SessionLog::Stop() {
    if (!active_) return;
    std::cout.flush();
    std::cerr.flush();
    std::fflush(nullptr);
    (void)::dup2(original_stdout_, STDOUT_FILENO);
    (void)::dup2(original_stderr_, STDERR_FILENO);
    Release();
    // Killing it would end whoever still writes to it, with SIGPIPE.
    if (writer_ > 0 && outlives_us_) (void)WaitWithin(writer_, kWriterGrace);
    if (writer_ > 0 && !outlives_us_) (void)Reap(writer_, kWriterGrace);
    writer_ = -1;
    active_ = false;
}

void SessionLog::Release() {
    if (original_stdout_ >= 0) ::close(original_stdout_);
    if (original_stderr_ >= 0) ::close(original_stderr_);
    original_stdout_ = -1;
    original_stderr_ = -1;
}

std::string SessionLog::Header(const runtime::Environment& environment, const runtime::Paths& paths,
                               std::string_view graphics_backend) const {
    const runtime::BuildInfo build = runtime::CurrentBuildInfo();
    const perf::HostHardware& hardware = perf::host_hardware();
    const fs::path executable = self_executable();
    std::string text = "[nightcap] version=" + build.version + " commit=" + build.git_commit;
    if (build.git_dirty == "true") text += " dirty=true";
    if (build.git_dirty == "unknown") text += " dirty=unknown";
    text += " build=" + build.build_type + " compiler=\"" + build.compiler + "\"\n";
    text += "[nightcap] started=" + iso_time(started_at_) + " package=" + package_kind(environment, executable) +
            " target=" + build.target;
    utsname host{};
    if (::uname(&host) == 0) {
        text += std::string(" host=\"") + host.sysname + " " + host.release + " " + host.machine + "\"";
    }
    text += " pid=" + std::to_string(::getpid()) + "\n";
    const unsigned threads = std::thread::hardware_concurrency();
    text += "[nightcap] cpu=\"" + hardware.cpu_model +
            "\" threads=" + (threads > 0 ? std::to_string(threads) : "unknown") + " ram=" + hardware.memory_text() +
            " gpu=\"" + hardware.graphics.devices + "\" gpu_driver=\"" + hardware.graphics.drivers +
            "\" display=" + display_kind(environment) +
            " graphics=" + (graphics_backend.empty() ? std::string("unknown") : std::string(graphics_backend)) + "\n";
    text += "[nightcap] executable=" + display_path(executable, paths.home()) +
            " config=" + display_path(paths.config_file(), paths.home()) + "\n";
    text += "[nightcap] log=" + display_path(path_, paths.home()) + "\n";
    if (!warning_.empty()) text += "[nightcap] warning=" + warning_ + "\n";
    return text;
}

Result<std::string> ReadLatestSessionLog(const fs::path& logs_root, std::size_t max_bytes) {
    constexpr std::string_view kNoLog = "No log yet. Start Nightcap once, then copy it.";
    const fs::path latest = logs_root / "latest.log";
    std::error_code error;
    const fs::file_status status = fs::symlink_status(latest, error);
    if (error || !fs::exists(status)) return fail(std::string(kNoLog));
    fs::path target = latest;
    if (fs::is_symlink(status)) {
        const fs::path link = fs::read_symlink(latest, error);
        if (error) return fail("Cannot read " + latest.string() + ": " + error.message());
        target = (link.is_absolute() ? link : logs_root / link).lexically_normal();
        if (target.parent_path() != (logs_root / "sessions").lexically_normal()) {
            return fail("Cannot read " + latest.string() + ": it does not point at a session log");
        }
        if (!fs::exists(fs::symlink_status(target, error))) return fail(std::string(kNoLog));
    }
    Result<std::string> text = runtime::ReadTextTail(target, max_bytes);
    if (!text) return fail("Cannot read " + text.error().message);
    std::size_t partial = 0;
    while (partial < text->size() && partial < 3 && (static_cast<unsigned char>((*text)[partial]) & 0xC0) == 0x80) {
        ++partial;
    }
    text->erase(0, partial);
    return text;
}

}
