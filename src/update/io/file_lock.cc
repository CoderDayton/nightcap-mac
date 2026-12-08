// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "update/io/file_lock.h"

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include <cerrno>
#include <thread>

namespace nightcap::update {
namespace {

std::string HolderPid(int fd) {
    char buffer[32] = {};
    const ssize_t count = pread(fd, buffer, sizeof(buffer) - 1, 0);
    if (count <= 0) return "unknown";
    std::string text(buffer, static_cast<std::size_t>(count));
    while (!text.empty() && (text.back() == '\n' || text.back() == ' ')) text.pop_back();
    return text.empty() ? "unknown" : text;
}

}  // namespace

FileLock::~FileLock() {
    if (fd_ >= 0) close(fd_);
}

FileLock::FileLock(FileLock&& other) noexcept : fd_(other.fd_) { other.fd_ = -1; }

FileLock& FileLock::operator=(FileLock&& other) noexcept {
    if (this != &other) {
        if (fd_ >= 0) close(fd_);
        fd_ = other.fd_;
        other.fd_ = -1;
    }
    return *this;
}

Result<std::optional<FileLock>> AcquireFileLock(const Path& file, std::chrono::milliseconds wait,
                                                const std::function<void()>& on_busy) {
    const int fd = open(file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) return fail("cannot open lock file " + file.string() + ": " + StrError(errno));
    const auto deadline = std::chrono::steady_clock::now() + wait;
    bool announced = false;
    while (true) {
        if (flock(fd, LOCK_EX | LOCK_NB) == 0) break;
        if (errno == EINTR) continue;
        if (errno != EWOULDBLOCK) {
            const int error = errno;
            close(fd);
            return fail("cannot lock " + file.string() + ": " + StrError(error));
        }
        if (!announced) {
            announced = true;
            if (on_busy) on_busy();
        }
        if (wait.count() <= 0) {
            close(fd);
            return std::optional<FileLock>();
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            const std::string holder = HolderPid(fd);
            close(fd);
            return fail("timed out waiting for the lock " + file.string() + " held by pid " + holder);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
    if (ftruncate(fd, 0) == 0) {
        const std::string pid = std::to_string(getpid()) + "\n";
        (void)pwrite(fd, pid.data(), pid.size(), 0);
    }
    FileLock lock;
    lock.fd_ = fd;
    return std::optional<FileLock>(std::move(lock));
}

}  // namespace nightcap::update
