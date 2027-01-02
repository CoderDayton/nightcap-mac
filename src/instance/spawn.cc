// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/instance/spawn.h"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <optional>
#include <string_view>
#include <system_error>
#include <utility>

#include "nightcap/base/fd.h"

#include "nightcap/instance/install.h"
#include "nightcap/instance/launch_link.h"

extern char** environ;

namespace nightcap::instance {
namespace {

namespace fs = std::filesystem;

struct Prepared {
    std::string program;
    std::vector<std::string> argument_storage;
    std::vector<std::string> environment_storage;
    std::vector<char*> argv;
    std::vector<char*> envp;
    std::string working_directory;
    bool own_environment = false;

    char* const* environment() const { return own_environment ? envp.data() : environ; }
};

bool inside(std::string_view path, std::string_view mount) {
    return path.starts_with(mount) && (path.size() == mount.size() || path[mount.size()] == '/');
}

std::optional<std::string> outside_mount(std::string_view entry, std::string_view mount) {
    const std::size_t equals = entry.find('=');
    if (equals == std::string_view::npos) return std::string(entry);
    const std::string_view name = entry.substr(0, equals);
    if (name == "APPDIR" || name == "APPIMAGE" || name == "ARGV0" || name == "OWD") return std::nullopt;
    const std::string_view value = entry.substr(equals + 1);
    if (value.find(mount) == std::string_view::npos) return std::string(entry);
    std::string kept;
    std::size_t start = 0;
    while (start <= value.size()) {
        const std::size_t colon = std::min(value.find(':', start), value.size());
        const std::string_view part = value.substr(start, colon - start);
        if (!part.empty() && !inside(part, mount)) {
            if (!kept.empty()) kept.push_back(':');
            kept.append(part);
        }
        start = colon + 1;
    }
    if (kept.empty()) return std::nullopt;
    return std::string(name) + "=" + kept;
}

Prepared prepare(const LaunchCommand& command) {
    Prepared prepared;
    prepared.program = command.program.string();
    prepared.argument_storage =
        command.arguments.empty() ? std::vector<std::string>{prepared.program} : command.arguments;
    prepared.environment_storage = command.environment;
    prepared.own_environment = !command.environment.empty();
    prepared.working_directory = command.working_directory.string();
    prepared.argv.reserve(prepared.argument_storage.size() + 1);
    for (std::string& argument : prepared.argument_storage) prepared.argv.push_back(argument.data());
    prepared.argv.push_back(nullptr);
    prepared.envp.reserve(prepared.environment_storage.size() + 1);
    for (std::string& entry : prepared.environment_storage) prepared.envp.push_back(entry.data());
    prepared.envp.push_back(nullptr);
    return prepared;
}

std::unexpected<Error> cannot_start(const std::string& program, int error) {
    return fail("cannot start " + program + ": " + std::error_code(error, std::generic_category()).message());
}

void report_errno(int descriptor, int error) {
    const char* bytes = reinterpret_cast<const char*>(&error);
    std::size_t done = 0;
    while (done < sizeof error) {
        const ssize_t n = ::write(descriptor, bytes + done, sizeof error - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return;
        done += static_cast<std::size_t>(n);
    }
}

void reset_signals() {
    struct sigaction action{};
    action.sa_handler = SIG_DFL;
    sigemptyset(&action.sa_mask);
    for (int signal_number = 1; signal_number < NSIG; ++signal_number) ::sigaction(signal_number, &action, nullptr);
    sigset_t empty;
    sigemptyset(&empty);
    ::sigprocmask(SIG_SETMASK, &empty, nullptr);
}

void exec_with_defaults(const Prepared& prepared) {
    reset_signals();
    if (!prepared.working_directory.empty()) (void)!::chdir(prepared.working_directory.c_str());
    ::execve(prepared.program.c_str(), prepared.argv.data(), prepared.environment());
}

[[noreturn]] void run_grandchild(const Prepared& prepared, int report) {
    exec_with_defaults(prepared);
    report_errno(report, errno);
    ::_exit(127);
}

// Closes everything past stderr but these two.
void close_all_but(int first, int second) {
    unsigned next = STDERR_FILENO + 1;
    for (const int kept : {std::min(first, second), std::max(first, second)}) {
        const auto at = static_cast<unsigned>(kept);
        if (at > next) ::close_range(next, at - 1, 0);
        next = std::max(next, at + 1);
    }
    ::close_range(next, ~0U, 0);
}

[[noreturn]] void run_after_exit(const Prepared& prepared, int read_end, int parent, std::string_view failure) {
    reset_signals();
    close_all_but(read_end, parent >= 0 ? parent : read_end);
    ::setsid();
    char byte;
    for (;;) {
        const ssize_t n = ::read(read_end, &byte, 1);
        if (n == 0) break;
        if (n < 0 && errno != EINTR) break;
    }
    // The kernel can close the pipe before it frees the parent's instance lock. Once the parent is gone, both are.
    struct pollfd gone{parent, POLLIN, 0};
    while (parent >= 0 && ::poll(&gone, 1, -1) < 0 && errno == EINTR) {
    }
    exec_with_defaults(prepared);
    (void)!::write(STDERR_FILENO, failure.data(), failure.size());
    ::_exit(127);
}

}

LaunchCommand this_launch(int argc, char** argv) {
    LaunchCommand command;
    command.program = install_identity();
    for (int i = 0; argv != nullptr && i < argc && argv[i] != nullptr; ++i) {
        const std::string_view argument = argv[i];
        if (argument == "--launch-uri") {
            ++i;
            continue;
        }
        if (is_roblox_launch_link(argument) || is_studio_sign_in_link(argument) || is_studio_edit_link(argument))
            continue;
        command.arguments.emplace_back(argument);
    }
    const char* app_dir = std::getenv("APPDIR");
    const std::string mount =
        app_dir != nullptr && app_dir[0] == '/' ? fs::path(app_dir).lexically_normal().string() : "";
    for (char** entry = environ; entry != nullptr && *entry != nullptr; ++entry) {
        std::optional<std::string> kept =
            mount.empty() ? std::optional<std::string>(*entry) : outside_mount(*entry, mount);
        if (kept) command.environment.push_back(std::move(*kept));
    }
    std::error_code error;
    fs::path current = fs::current_path(error);
    if (!error) command.working_directory = std::move(current);
    return command;
}

Result<void> spawn_detached(const LaunchCommand& command) {
    const Prepared prepared = prepare(command);
    int ends[2];
    if (::pipe2(ends, O_CLOEXEC) != 0) return cannot_start(prepared.program, errno);
    UniqueFd read_end(ends[0]);
    UniqueFd write_end(ends[1]);
    const pid_t middle = ::_Fork();
    if (middle < 0) return cannot_start(prepared.program, errno);
    if (middle == 0) {
        ::close(read_end.get());
        ::setsid();
        const pid_t grandchild = ::_Fork();
        if (grandchild < 0) {
            report_errno(write_end.get(), errno);
            ::_exit(1);
        }
        if (grandchild > 0) ::_exit(0);
        run_grandchild(prepared, write_end.get());
    }
    write_end = UniqueFd();
    int status = 0;
    while (::waitpid(middle, &status, 0) < 0 && errno == EINTR) {
    }
    int reported = 0;
    std::size_t done = 0;
    char* bytes = reinterpret_cast<char*>(&reported);
    while (done < sizeof reported) {
        const ssize_t n = ::read(read_end.get(), bytes + done, sizeof reported - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        done += static_cast<std::size_t>(n);
    }
    if (done == sizeof reported) return cannot_start(prepared.program, reported);
    return {};
}

Result<void> spawn_after_exit(const LaunchCommand& command) {
    const Prepared prepared = prepare(command);
    const std::string failure = "nightcap: cannot start " + prepared.program + "\n";
    int ends[2];
    if (::pipe2(ends, O_CLOEXEC) != 0) return cannot_start(prepared.program, errno);
    // Close-on-exec by itself. Without it, as on a kernel that has none, the pipe alone decides.
    const UniqueFd self(static_cast<int>(::syscall(SYS_pidfd_open, ::getpid(), 0)));
    const pid_t child = ::_Fork();
    if (child < 0) {
        const int error = errno;
        ::close(ends[0]);
        ::close(ends[1]);
        return cannot_start(prepared.program, error);
    }
    if (child == 0) run_after_exit(prepared, ends[0], self.get(), failure);
    ::close(ends[0]);
    return {};
}

Result<void> replace_process(const LaunchCommand& command) {
    const Prepared prepared = prepare(command);
    std::vector<std::pair<int, struct sigaction>> ignored;
    for (int signal_number = 1; signal_number < NSIG; ++signal_number) {
        struct sigaction current{};
        if (::sigaction(signal_number, nullptr, &current) != 0) continue;
        if ((current.sa_flags & SA_SIGINFO) == 0 && current.sa_handler == SIG_IGN)
            ignored.emplace_back(signal_number, current);
    }
    struct sigaction default_action{};
    default_action.sa_handler = SIG_DFL;
    sigemptyset(&default_action.sa_mask);
    for (const auto& entry : ignored) ::sigaction(entry.first, &default_action, nullptr);
    sigset_t empty;
    sigset_t previous;
    sigemptyset(&empty);
    ::pthread_sigmask(SIG_SETMASK, &empty, &previous);
    ::close_range(3, ~0U, CLOSE_RANGE_CLOEXEC);
    if (!prepared.working_directory.empty()) (void)!::chdir(prepared.working_directory.c_str());
    ::execve(prepared.program.c_str(), prepared.argv.data(), prepared.environment());
    const int error = errno;
    ::pthread_sigmask(SIG_SETMASK, &previous, nullptr);
    for (const auto& [signal_number, saved] : ignored) ::sigaction(signal_number, &saved, nullptr);
    return cannot_start(prepared.program, error);
}

}
