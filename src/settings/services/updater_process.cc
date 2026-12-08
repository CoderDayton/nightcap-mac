// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "settings/services/updater_process.h"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>

#include "diagnostics/process.h"

extern char** environ;

namespace nightcap::settings {
namespace {

using Clock = std::chrono::steady_clock;

constexpr std::size_t kOutputLimit = 16u << 10;
constexpr std::chrono::milliseconds kTermGrace{500};

void ReadInto(int descriptor, std::string& into, bool& open) {
    char buffer[4096];
    const ssize_t got = ::read(descriptor, buffer, sizeof(buffer));
    if (got > 0) {
        into.append(buffer, std::min<std::size_t>(static_cast<std::size_t>(got),
                                                  kOutputLimit - std::min(into.size(), kOutputLimit)));
    } else if (got == 0 || (errno != EINTR && errno != EAGAIN)) {
        open = false;
    }
}

}

std::string LastLine(std::string_view text) {
    while (!text.empty() && (text.back() == '\n' || text.back() == ' ')) text.remove_suffix(1);
    const std::size_t start = text.rfind('\n');
    return std::string(start == std::string_view::npos ? text : text.substr(start + 1));
}

Result<HelperRun> RunHelper(const std::filesystem::path& program, const std::vector<std::string>& args,
                            std::stop_token stop, std::chrono::milliseconds timeout, std::string_view what) {
    const std::string cannot_start = "cannot start " + std::string(what) + ": ";
    int out[2] = {-1, -1};
    int err[2] = {-1, -1};
    if (::pipe2(out, O_CLOEXEC) != 0) return fail(cannot_start + std::strerror(errno));
    if (::pipe2(err, O_CLOEXEC) != 0) {
        const int saved = errno;
        ::close(out[0]), ::close(out[1]);
        return fail(cannot_start + std::strerror(saved));
    }
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, out[1], STDOUT_FILENO);
    posix_spawn_file_actions_adddup2(&actions, err[1], STDERR_FILENO);
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    const std::string path = program.string();
    std::vector<char*> argv = {const_cast<char*>(path.c_str())};
    for (const std::string& arg : args) argv.push_back(const_cast<char*>(arg.c_str()));
    argv.push_back(nullptr);
    pid_t pid = -1;
    const diagnostics::DefaultSignals signals;
    const int spawned = ::posix_spawn(&pid, path.c_str(), &actions, signals.get(), argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    ::close(out[1]), ::close(err[1]);
    if (spawned != 0) {
        ::close(out[0]), ::close(err[0]);
        return fail(cannot_start + std::strerror(spawned));
    }
    HelperRun finished;
    bool out_open = true;
    bool err_open = true;
    bool stopped = false;
    const Clock::time_point deadline = Clock::now() + timeout;
    while (out_open || err_open) {
        if (stop.stop_requested() || Clock::now() >= deadline) {
            stopped = true;
            ::kill(pid, SIGTERM);
            break;
        }
        pollfd fds[2] = {{out_open ? out[0] : -1, POLLIN, 0}, {err_open ? err[0] : -1, POLLIN, 0}};
        if (::poll(fds, 2, 100) < 0 && errno != EINTR) {
            stopped = true;
            ::kill(pid, SIGTERM);
            break;
        }
        if (fds[0].revents != 0) ReadInto(out[0], finished.out, out_open);
        if (fds[1].revents != 0) ReadInto(err[0], finished.err, err_open);
    }
    ::close(out[0]), ::close(err[0]);
    if (!stopped) {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now());
        if (const std::optional<int> status =
                diagnostics::WaitWithin(pid, std::max(left, std::chrono::milliseconds(0)))) {
            finished.status = *status;
            return finished;
        }
        stopped = true;
        ::kill(pid, SIGTERM);
    }
    (void)diagnostics::Reap(pid, kTermGrace);
    if (stopped)
        return fail(stop.stop_requested() ? "the check was cancelled" : std::string(what) + " did not answer in time");
    return finished;
}

}
