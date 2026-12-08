// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/auth/private_file.h"

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <optional>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "nightcap/auth/secure_string.h"
#include "nightcap/base/fd.h"

namespace nightcap::auth {
namespace {

namespace fs = std::filesystem;

using Fd = UniqueFd;

constexpr auto kLockWait = std::chrono::seconds(1);

std::atomic<unsigned> g_temp_counter{0};

bool open_ok(const Fd& fd) { return fd.get() >= 0; }

std::string error_text(int error) { return std::error_code(error, std::generic_category()).message(); }

std::unexpected<Error> fail_errno(const fs::path& path, std::string_view what, int error) {
    return fail(path.string() + ": " + std::string(what) + ": " + error_text(error));
}

bool same_contents_stamp(const struct stat& a, const struct stat& b) {
    return a.st_size == b.st_size && a.st_mtim.tv_sec == b.st_mtim.tv_sec && a.st_mtim.tv_nsec == b.st_mtim.tv_nsec &&
           a.st_ctim.tv_sec == b.st_ctim.tv_sec && a.st_ctim.tv_nsec == b.st_ctim.tv_nsec;
}

Result<void> check_private(const fs::path& path, const struct stat& info) {
    if (!S_ISREG(info.st_mode)) return fail(path.string() + ": not a regular file");
    if (info.st_uid != ::geteuid()) return fail(path.string() + ": not owned by this user");
    if ((info.st_mode & 077) != 0) return fail(path.string() + ": readable or writable by other users");
    if (info.st_size < 0 || static_cast<std::size_t>(info.st_size) > kPrivateFileLimit) {
        return fail(path.string() + ": larger than " + std::to_string(kPrivateFileLimit) + " bytes");
    }
    return {};
}

Result<std::optional<std::string>> read_open(int fd, const fs::path& path, const struct stat& before) {
    const auto size = static_cast<std::size_t>(before.st_size);
    const std::size_t capacity = std::min(size + 1, kPrivateFileLimit);
    std::string buffer(capacity, '\0');
    std::size_t total = 0;
    while (total < capacity) {
        const ssize_t n = ::read(fd, buffer.data() + total, capacity - total);
        if (n < 0) {
            if (errno == EINTR) continue;
            const int error = errno;
            wipe(buffer);
            return fail_errno(path, "read failed", error);
        }
        if (n == 0) break;
        total += static_cast<std::size_t>(n);
    }
    struct stat after{};
    if (::fstat(fd, &after) != 0) {
        const int error = errno;
        wipe(buffer);
        return fail_errno(path, "stat failed", error);
    }
    if (!same_contents_stamp(before, after) || total != size) {
        wipe(buffer);
        return std::optional<std::string>();
    }
    buffer.resize(total);
    return std::optional<std::string>(std::move(buffer));
}

Result<void> lock_exclusive(int fd, const fs::path& path) {
    const auto deadline = std::chrono::steady_clock::now() + kLockWait;
    while (::flock(fd, LOCK_EX | LOCK_NB) != 0) {
        if (errno == EINTR) continue;
        if (errno != EWOULDBLOCK) return fail_errno(path, "cannot lock", errno);
        if (std::chrono::steady_clock::now() >= deadline) return fail(path.string() + ": another writer is saving it");
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return {};
}

Result<Fd> take_writer_lock(int directory, const fs::path& path) {
    const std::string name = "." + path.filename().string() + ".lock";
    Fd lock(::openat(directory, name.c_str(), O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600));
    if (!open_ok(lock)) return fail_errno(path, "cannot open the lock file", errno);
    struct stat info{};
    if (::fstat(lock.get(), &info) != 0) return fail_errno(path, "cannot stat the lock file", errno);
    if (!S_ISREG(info.st_mode) || info.st_uid != ::geteuid() || info.st_nlink != 1) {
        return fail(path.string() + ": the lock file is not a private regular file");
    }
    NIGHTCAP_TRY_VOID(lock_exclusive(lock.get(), path));
    return lock;
}

Result<fs::path> normal_path(const fs::path& path) {
    std::error_code error;
    fs::path absolute = fs::absolute(path, error);
    if (error) return fail(path.string() + ": " + error.message());
    absolute = absolute.lexically_normal();
    const fs::path name = absolute.filename();
    if (name.empty() || name == "." || name == "..") return fail(path.string() + ": not a file path");
    return absolute;
}

struct Parents {
    std::vector<fs::path> created;
    fs::path existing;
};

Result<Parents> make_parents(const fs::path& directory) {
    Parents parents;
    fs::path current = directory;
    while (true) {
        struct stat info{};
        if (::lstat(current.c_str(), &info) == 0) break;
        if (errno != ENOENT) return fail_errno(current, "cannot stat", errno);
        parents.created.push_back(current);
        const fs::path up = current.parent_path();
        if (up == current) return fail(directory.string() + ": no existing parent directory");
        current = up;
    }
    parents.existing = current;
    for (auto it = parents.created.rbegin(); it != parents.created.rend(); ++it) {
        if (::mkdir(it->c_str(), 0700) != 0 && errno != EEXIST)
            return fail_errno(*it, "cannot create the directory", errno);
    }
    return parents;
}

Result<void> sync_directory(const fs::path& directory) {
    Fd fd(::open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    if (!open_ok(fd)) return fail_errno(directory, "cannot open to sync", errno);
    if (::fsync(fd.get()) != 0) return fail_errno(directory, "fsync failed", errno);
    return {};
}

Result<Fd> open_private_directory(const fs::path& directory) {
    struct stat by_path{};
    if (::lstat(directory.c_str(), &by_path) != 0) return fail_errno(directory, "cannot stat", errno);
    if (!S_ISDIR(by_path.st_mode)) return fail(directory.string() + ": not a directory");
    if (by_path.st_uid != ::geteuid()) return fail(directory.string() + ": not owned by this user");
    Fd fd(::open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    if (!open_ok(fd)) return fail_errno(directory, "cannot open", errno);
    struct stat opened{};
    if (::fstat(fd.get(), &opened) != 0) return fail_errno(directory, "cannot stat", errno);
    if (opened.st_dev != by_path.st_dev || opened.st_ino != by_path.st_ino) {
        return fail(directory.string() + ": replaced while it was opened");
    }
    return fd;
}

Result<void> write_all(int fd, std::string_view bytes, const fs::path& path) {
    std::size_t done = 0;
    while (done < bytes.size()) {
        const ssize_t n = ::write(fd, bytes.data() + done, bytes.size() - done);
        if (n < 0) {
            if (errno == EINTR) continue;
            return fail_errno(path, "write failed", errno);
        }
        done += static_cast<std::size_t>(n);
    }
    return {};
}

}

Result<PrivateRead> read_private_file(const fs::path& path) {
    Fd fd(::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW));
    if (!open_ok(fd)) {
        if (errno == ENOENT) return PrivateRead{ReadOutcome::kMissing, {}};
        return fail_errno(path, "cannot open", errno);
    }
    struct stat info{};
    if (::fstat(fd.get(), &info) != 0) return fail_errno(path, "cannot stat", errno);
    NIGHTCAP_TRY_VOID(check_private(path, info));
    NIGHTCAP_TRY(bytes, read_open(fd.get(), path, info));
    if (!bytes) return fail(path.string() + ": changed while it was read");
    if (bytes->empty()) return PrivateRead{ReadOutcome::kMissing, {}};
    return PrivateRead{ReadOutcome::kFound, std::move(*bytes)};
}

Result<void> write_private_file(const fs::path& path, std::string_view bytes) {
    if (bytes.empty()) return fail(path.string() + ": refusing to write an empty file");
    if (bytes.size() > kPrivateFileLimit) return fail(path.string() + ": too large to save");
    NIGHTCAP_TRY(target, normal_path(path));
    const fs::path parent = target.parent_path();
    const std::string name = target.filename().string();
    NIGHTCAP_TRY(parents, make_parents(parent));
    std::error_code resolve_error;
    const fs::path real_parent = fs::canonical(parent, resolve_error);
    if (resolve_error) return fail(parent.string() + ": " + resolve_error.message());
    NIGHTCAP_TRY(directory, open_private_directory(real_parent));
    NIGHTCAP_TRY(lock, take_writer_lock(directory.get(), target));

    struct stat existing{};
    if (::fstatat(directory.get(), name.c_str(), &existing, AT_SYMLINK_NOFOLLOW) == 0) {
        if (!S_ISREG(existing.st_mode) || existing.st_uid != ::geteuid() || existing.st_nlink != 1) {
            return fail(target.string() + ": exists and is not a private regular file");
        }
    } else if (errno != ENOENT) {
        return fail_errno(target, "cannot stat", errno);
    }

    const std::string temporary =
        "." + name + ".tmp-" + std::to_string(::getpid()) + "-" + std::to_string(g_temp_counter.fetch_add(1));
    Fd out(::openat(directory.get(), temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600));
    if (!open_ok(out)) return fail_errno(target, "cannot create the temporary file", errno);
    const auto abandon = [&](std::unexpected<Error> error) -> Result<void> {
        ::unlinkat(directory.get(), temporary.c_str(), 0);
        return error;
    };
    if (::fchmod(out.get(), 0600) != 0)
        return abandon(fail_errno(target, "cannot make the temporary file private", errno));
    if (auto written = write_all(out.get(), bytes, target); !written) return abandon(std::unexpected(written.error()));
    if (::fsync(out.get()) != 0) return abandon(fail_errno(target, "fsync failed", errno));
    if (::close(out.release()) != 0) return abandon(fail_errno(target, "close failed", errno));
    if (::renameat(directory.get(), temporary.c_str(), directory.get(), name.c_str()) != 0) {
        return abandon(fail_errno(target, "rename failed", errno));
    }
    if (::fsync(directory.get()) != 0) return fail_errno(parent, "fsync failed", errno);
    if (!parents.created.empty()) {
        for (const fs::path& created : parents.created) NIGHTCAP_TRY_VOID(sync_directory(created));
        NIGHTCAP_TRY_VOID(sync_directory(parents.existing));
    }
    return {};
}

Result<bool> remove_private_file_if(const fs::path& path, std::string_view expected) {
    NIGHTCAP_TRY(target, normal_path(path));
    const fs::path parent = target.parent_path();
    const std::string name = target.filename().string();
    std::error_code resolve_error;
    const fs::path real_parent = fs::canonical(parent, resolve_error);
    if (resolve_error == std::errc::no_such_file_or_directory) return true;
    if (resolve_error) return fail(parent.string() + ": " + resolve_error.message());
    Fd directory(::open(real_parent.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    if (!open_ok(directory)) {
        if (errno == ENOENT) return true;
        return fail_errno(parent, "cannot open", errno);
    }
    NIGHTCAP_TRY(lock, take_writer_lock(directory.get(), target));
    Fd file(::openat(directory.get(), name.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
    if (!open_ok(file)) {
        if (errno == ENOENT) return true;
        return fail_errno(target, "cannot open", errno);
    }
    NIGHTCAP_TRY_VOID(lock_exclusive(file.get(), target));
    struct stat info{};
    if (::fstat(file.get(), &info) != 0) return fail_errno(target, "cannot stat", errno);
    NIGHTCAP_TRY_VOID(check_private(target, info));
    if (info.st_nlink != 1) return fail(target.string() + ": has more than one link");
    NIGHTCAP_TRY(bytes, read_open(file.get(), target, info));
    if (!bytes) return false;
    const bool same = *bytes == expected;
    wipe(*bytes);
    if (!same) return false;

    struct stat now{};
    if (::fstatat(directory.get(), name.c_str(), &now, AT_SYMLINK_NOFOLLOW) != 0) {
        if (errno == ENOENT) return true;
        return fail_errno(target, "cannot stat", errno);
    }
    if (now.st_dev != info.st_dev || now.st_ino != info.st_ino || !same_contents_stamp(now, info)) return false;
    if (::unlinkat(directory.get(), name.c_str(), 0) != 0) {
        if (errno == ENOENT) return true;
        return fail_errno(target, "cannot remove", errno);
    }
    if (::fsync(directory.get()) != 0) return fail_errno(parent, "fsync failed", errno);
    return true;
}

}
