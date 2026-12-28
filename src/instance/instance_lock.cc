// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/instance/instance_lock.h"

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <system_error>
#include <thread>

namespace nightcap::instance {
namespace {

namespace fs = std::filesystem;

constexpr auto kRetryInterval = std::chrono::milliseconds(100);

std::unexpected<Error> fail_errno(const fs::path& path, const char* what, int error) {
    return fail(path.string() + ": " + what + ": " + std::error_code(error, std::generic_category()).message());
}

int open_retrying(const fs::path& path, int flags, mode_t mode) {
    int descriptor;
    do {
        descriptor = ::open(path.c_str(), flags, mode);
    } while (descriptor < 0 && errno == EINTR);
    return descriptor;
}

struct flock whole_file_write_lock() {
    struct flock lock{};
    lock.l_type = F_WRLCK;
    lock.l_whence = SEEK_SET;
    lock.l_start = 0;
    lock.l_len = 0;
    lock.l_pid = 0;
    return lock;
}

}

Result<InstanceLock> InstanceLock::acquire(const fs::path& file) {
    UniqueFd descriptor(open_retrying(file, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600));
    if (descriptor.get() < 0) return fail_errno(file, "cannot open the lock file", errno);
    struct stat info{};
    if (::fstat(descriptor.get(), &info) != 0) return fail_errno(file, "cannot stat the lock file", errno);
    if (!S_ISREG(info.st_mode)) return fail(file.string() + ": the lock file is not a regular file");
    if (info.st_uid != ::getuid()) return fail(file.string() + ": the lock file is not owned by this user");
    if ((info.st_mode & 07777) != 0600 && ::fchmod(descriptor.get(), 0600) != 0) {
        return fail_errno(file, "cannot make the lock file private", errno);
    }
    struct flock lock = whole_file_write_lock();
    int result;
    do {
        result = ::fcntl(descriptor.get(), F_OFD_SETLK, &lock);
    } while (result != 0 && errno == EINTR);
    if (result != 0) {
        if (errno == EAGAIN || errno == EACCES) return InstanceLock(file, UniqueFd());
        return fail_errno(file, "cannot lock", errno);
    }
    do {
        result = ::flock(descriptor.get(), LOCK_EX | LOCK_NB);
    } while (result != 0 && errno == EINTR);
    if (result != 0) {
        if (errno == EWOULDBLOCK) return InstanceLock(file, UniqueFd());
        return fail_errno(file, "cannot lock", errno);
    }
    return InstanceLock(file, std::move(descriptor));
}

Result<InstanceLock> InstanceLock::acquire_within(const fs::path& file, std::chrono::milliseconds wait) {
    const auto deadline = std::chrono::steady_clock::now() + wait;
    for (;;) {
        NIGHTCAP_TRY(lock, acquire(file));
        const auto now = std::chrono::steady_clock::now();
        if (lock.owned() || now >= deadline) return lock;
        std::this_thread::sleep_for(std::min<std::chrono::steady_clock::duration>(kRetryInterval, deadline - now));
    }
}

Result<InstanceLock> InstanceLock::adopt(const fs::path& file, int descriptor) {
    struct stat ours{};
    struct stat named{};
    if (descriptor <= STDERR_FILENO || ::fstat(descriptor, &ours) != 0) return fail("no lock was handed over");
    if (::stat(file.c_str(), &named) != 0) return fail_errno(file, "cannot stat the lock file", errno);
    if (ours.st_dev != named.st_dev || ours.st_ino != named.st_ino) {
        return fail(file.string() + ": the lock handed over is for another file");
    }
    if (::fcntl(descriptor, F_SETFD, FD_CLOEXEC) != 0) return fail_errno(file, "cannot keep the lock", errno);
    return InstanceLock(file, UniqueFd(descriptor));
}

Result<bool> lock_held(const fs::path& file) {
    UniqueFd descriptor(open_retrying(file, O_RDONLY | O_CLOEXEC | O_NOFOLLOW, 0));
    if (descriptor.get() < 0) {
        if (errno == ENOENT) return false;
        return fail_errno(file, "cannot open the lock file", errno);
    }
    struct flock lock = whole_file_write_lock();
    int result;
    do {
        result = ::fcntl(descriptor.get(), F_OFD_GETLK, &lock);
    } while (result != 0 && errno == EINTR);
    if (result != 0) return fail_errno(file, "cannot query the lock", errno);
    return lock.l_type != F_UNLCK;
}

}
