// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "studio/hub.h"

#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <thread>

#include "nightcap/base/fd.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/instance/instance_dir.h"
#include "nightcap/instance/instance_lock.h"
#include "nightcap/instance/spawn.h"

namespace nightcap::run {
namespace {

constexpr int kReadyWaitMs = 5000;
constexpr std::chrono::milliseconds kWindowCheck{500};

ino_t inode_of(const std::filesystem::path& file) {
    struct stat info{};
    return ::stat(file.c_str(), &info) == 0 ? info.st_ino : 0;
}

// A pipe it was started with is someone's to wait on: Studio's exit waits for its log's.
void keep_only(int ready) {
    ::close_range(STDERR_FILENO + 1, static_cast<unsigned>(ready - 1), 0);
    ::close_range(static_cast<unsigned>(ready + 1), ~0U, 0);
}

void let_go_of_output() {
    const UniqueFd nothing(::open("/dev/null", O_RDWR | O_CLOEXEC));
    for (int fd = STDIN_FILENO; nothing.get() >= 0 && fd <= STDERR_FILENO; ++fd) ::dup2(nothing.get(), fd);
}

bool spawn_and_wait(const std::string& program) {
    int ends[2];
    if (::pipe2(ends, O_CLOEXEC) != 0) return false;
    UniqueFd read_end(ends[0]);
    UniqueFd write_end(ends[1]);
    instance::LaunchCommand command;
    command.program = program;
    command.arguments = {program, "--studio-hub"};
    for (char** entry = environ; entry != nullptr && *entry != nullptr; ++entry)
        command.environment.emplace_back(*entry);
    command.environment.push_back(std::string(kStudioHubVariable) + "=" + std::to_string(write_end.get()));
    if (::fcntl(write_end.get(), F_SETFD, 0) != 0) return false;
    const Result<void> started = instance::spawn_detached(command);
    write_end = UniqueFd();
    if (!started) {
        std::fprintf(stderr, "[nightcap] %s\n", started.error().message.c_str());
        return false;
    }
    pollfd answer{read_end.get(), POLLIN, 0};
    int polled;
    do {
        polled = ::poll(&answer, 1, kReadyWaitMs);
    } while (polled < 0 && errno == EINTR);
    char byte;
    return polled > 0 && ::read(read_end.get(), &byte, 1) == 1;
}

}  // namespace

bool start_studio_hub(const std::string& program) {
    const bool started = spawn_and_wait(program);
    if (!started) std::fputs("[nightcap] closing this Studio will cut off any others it opens\n", stderr);
    return started;
}

int run_studio_hub(int ready) {
    keep_only(ready);
    const auto dir = instance::InstanceDir::from_environment();
    if (!dir || !darwin::host_mach_session(dir->sockets())) return 1;
    const std::filesystem::path socket = dir->sockets() / "mach.sock";
    const ino_t ours = inode_of(socket);
    let_go_of_output();
    (void)!::write(ready, "", 1);
    ::close(ready);
    // Every window holds Studio's lock from its start. Free twice running, so the last one's death has been passed on;
    // a new socket means a later Studio started its own.
    for (int unheld = 0; unheld < 2 && inode_of(socket) == ours;) {
        std::this_thread::sleep_for(kWindowCheck);
        const Result<bool> held = instance::lock_held(dir->lock_path());
        unheld = held && *held ? 0 : unheld + 1;
    }
    return 0;
}

}  // namespace nightcap::run
