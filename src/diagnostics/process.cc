// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "process.h"

#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>

#include <cerrno>
#include <cstring>
#include <thread>

namespace nightcap::diagnostics {

Result<UniqueFd> SpareCopy(int fd) {
    constexpr int kFirstSpareFd = 10;
    UniqueFd copy(::fcntl(fd, F_DUPFD_CLOEXEC, kFirstSpareFd));
    if (copy.get() < 0) return fail(std::strerror(errno));
    return copy;
}

SpawnActions::SpawnActions() : ready_(::posix_spawn_file_actions_init(&actions_) == 0) {}

SpawnActions::~SpawnActions() {
    if (ready_) ::posix_spawn_file_actions_destroy(&actions_);
}

bool SpawnActions::Dup2(int from, int to) {
    return ready_ && ::posix_spawn_file_actions_adddup2(&actions_, from, to) == 0;
}

bool SpawnActions::OpenNull(int to, int flags) {
    return ready_ && ::posix_spawn_file_actions_addopen(&actions_, to, "/dev/null", flags, 0) == 0;
}

bool SpawnActions::CloseFrom(int fd) {
    return ready_ && ::posix_spawn_file_actions_addclosefrom_np(&actions_, fd) == 0;
}

DefaultSignals::DefaultSignals() {
    if (::posix_spawnattr_init(&attributes_) != 0) return;
    sigset_t all;
    sigset_t none;
    sigfillset(&all);
    sigemptyset(&none);
    ready_ = ::posix_spawnattr_setsigdefault(&attributes_, &all) == 0 &&
             ::posix_spawnattr_setsigmask(&attributes_, &none) == 0 &&
             ::posix_spawnattr_setflags(&attributes_, POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK) == 0;
    if (!ready_) ::posix_spawnattr_destroy(&attributes_);
}

DefaultSignals::~DefaultSignals() {
    if (ready_) ::posix_spawnattr_destroy(&attributes_);
}

std::optional<int> WaitWithin(pid_t pid, std::chrono::milliseconds grace) {
    const auto deadline = std::chrono::steady_clock::now() + grace;
    for (;;) {
        int status = 0;
        const pid_t done = ::waitpid(pid, &status, WNOHANG);
        if (done == pid) return status;
        if (done < 0 && errno != EINTR) return -1;
        if (std::chrono::steady_clock::now() >= deadline) return std::nullopt;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

int Reap(pid_t pid, std::chrono::milliseconds grace) {
    if (const std::optional<int> status = WaitWithin(pid, grace)) return *status;
    (void)::kill(pid, SIGKILL);
    int status = 0;
    while (::waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) return -1;
    }
    return status;
}

}
