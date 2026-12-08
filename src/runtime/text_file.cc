// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/runtime/text_file.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <system_error>

#include "atomic_write.h"
#include "nightcap/base/fd.h"

namespace nightcap::runtime {
namespace {

namespace fs = std::filesystem;

constexpr std::size_t kReadChunk = 16 * 1024;

std::string name_of(const fs::path& path) { return path.filename().string(); }

Result<std::size_t> read_some(int fd, char* buffer, std::size_t size) {
    for (;;) {
        const ssize_t got = ::read(fd, buffer, size);
        if (got >= 0) return static_cast<std::size_t>(got);
        if (errno != EINTR) return fail(std::strerror(errno));
    }
}

struct Temporary {
    UniqueFd fd;
    fs::path path;
};

Result<Temporary> create_temporary(const fs::path& target) {
    const fs::path directory = target.has_parent_path() ? target.parent_path() : fs::path(".");
    std::string pattern = (directory / ("." + name_of(target) + ".tmp.XXXXXX")).string();
    UniqueFd fd(::mkostemp(pattern.data(), O_CLOEXEC));
    if (fd.get() < 0 || ::fchmod(fd.get(), S_IRUSR | S_IWUSR) != 0) {
        const int error = errno;
        if (fd.get() >= 0) ::unlink(pattern.c_str());
        return fail(name_of(target) + ": " + ErrnoMessage("cannot create a temporary file", error));
    }
    return Temporary{std::move(fd), fs::path(pattern)};
}

Result<void> write_failure(const fs::path& target, const fs::path& temporary, int error) {
    ::unlink(temporary.c_str());
    return fail(name_of(target) + ": " + ErrnoMessage("cannot write the temporary file", error));
}

bool stop(const StopAt& stop_at, WriteStage stage) { return stop_at && stop_at(stage); }

Result<void> stopped() { return fail("stopped before the write finished"); }

void sync_directory(const fs::path& target) {
    const fs::path directory = target.has_parent_path() ? target.parent_path() : fs::path(".");
    const UniqueFd fd(::open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    if (fd.get() >= 0) (void)::fsync(fd.get());
}

}

std::string ErrnoMessage(std::string_view action, int error_number) {
    return std::string(action) + ": " + std::strerror(error_number);
}

bool WriteAll(int fd, std::string_view bytes) {
    while (!bytes.empty()) {
        const ssize_t wrote = ::write(fd, bytes.data(), bytes.size());
        if (wrote < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        bytes.remove_prefix(static_cast<std::size_t>(wrote));
    }
    return true;
}

TextRead ReadTextFile(const fs::path& path, bool missing_ok, std::size_t limit) {
    TextRead result;
    const std::string name = name_of(path);
    const UniqueFd fd(::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
    if (fd.get() < 0) {
        const int error = errno;
        if (error == ENOENT && missing_ok) {
            result.missing = true;
        } else if (error == ELOOP) {
            result.error = name + ": refusing to read through a symlink";
        } else {
            result.error = name + ": " + ErrnoMessage("cannot open the file", error);
        }
        return result;
    }
    struct stat info{};
    if (::fstat(fd.get(), &info) != 0 || !S_ISREG(info.st_mode)) {
        result.error = name + ": the file must be a regular file";
        return result;
    }
    const std::size_t wanted = limit == kNoReadLimit ? kNoReadLimit : limit + 1;
    std::array<char, kReadChunk> buffer{};
    while (result.text.size() < wanted) {
        const std::size_t room = std::min(buffer.size(), wanted - result.text.size());
        const Result<std::size_t> got = read_some(fd.get(), buffer.data(), room);
        if (!got) {
            result.text.clear();
            result.error = name + ": cannot read the file: " + got.error().message;
            return result;
        }
        if (*got == 0) break;
        result.text.append(buffer.data(), *got);
    }
    return result;
}

Result<std::string> ReadTextTail(const fs::path& path, std::size_t max_bytes) {
    const UniqueFd fd(::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
    if (fd.get() < 0) return fail(path.string() + ": " + std::strerror(errno));
    struct stat info{};
    if (::fstat(fd.get(), &info) != 0 || !S_ISREG(info.st_mode)) return fail(path.string() + ": not a regular file");
    const auto size = static_cast<std::uintmax_t>(info.st_size);
    if (size > max_bytes && ::lseek(fd.get(), static_cast<off_t>(size - max_bytes), SEEK_SET) < 0) {
        return fail(path.string() + ": " + std::strerror(errno));
    }
    std::string text;
    std::array<char, kReadChunk> buffer{};
    while (text.size() < max_bytes) {
        const std::size_t room = std::min(buffer.size(), max_bytes - text.size());
        const Result<std::size_t> got = read_some(fd.get(), buffer.data(), room);
        if (!got) return fail(path.string() + ": " + got.error().message);
        if (*got == 0) break;
        text.append(buffer.data(), *got);
    }
    return text;
}

Result<fs::path> WritePrivateTemporary(const fs::path& target, std::string_view contents) {
    NIGHTCAP_TRY(temporary, create_temporary(target));
    if (!WriteAll(temporary.fd.get(), contents) || ::fsync(temporary.fd.get()) != 0) {
        const int error = errno;
        return std::unexpected(write_failure(target, temporary.path, error).error());
    }
    if (::close(temporary.fd.release()) != 0) {
        const int error = errno;
        return std::unexpected(write_failure(target, temporary.path, error).error());
    }
    return temporary.path;
}

Result<void> AtomicWritePrivateStoppingAt(const fs::path& target, std::string_view contents, const StopAt& stop_at) {
    NIGHTCAP_TRY(temporary, create_temporary(target));
    if (stop(stop_at, WriteStage::kCreated)) return stopped();
    const std::size_t half = contents.size() / 2;
    if (!WriteAll(temporary.fd.get(), contents.substr(0, half))) return write_failure(target, temporary.path, errno);
    if (stop(stop_at, WriteStage::kHalfWritten)) return stopped();
    if (!WriteAll(temporary.fd.get(), contents.substr(half))) return write_failure(target, temporary.path, errno);
    if (stop(stop_at, WriteStage::kWritten)) return stopped();
    if (::fsync(temporary.fd.get()) != 0) return write_failure(target, temporary.path, errno);
    if (stop(stop_at, WriteStage::kSynced)) return stopped();
    if (::close(temporary.fd.release()) != 0) return write_failure(target, temporary.path, errno);
    if (::rename(temporary.path.c_str(), target.c_str()) != 0) {
        const int error = errno;
        ::unlink(temporary.path.c_str());
        return fail(name_of(target) + ": " + ErrnoMessage("cannot replace the file", error));
    }
    if (stop(stop_at, WriteStage::kRenamed)) return stopped();
    sync_directory(target);
    return {};
}

Result<void> AtomicWritePrivate(const fs::path& target, std::string_view contents) {
    return AtomicWritePrivateStoppingAt(target, contents, nullptr);
}

Result<void> CreatePrivateFile(const fs::path& path, std::string_view contents) {
    UniqueFd fd(::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, S_IRUSR | S_IWUSR));
    if (fd.get() < 0) return fail(path.string() + ": " + ErrnoMessage("cannot create the file", errno));
    if (::fchmod(fd.get(), S_IRUSR | S_IWUSR) != 0 || !WriteAll(fd.get(), contents) || ::fsync(fd.get()) != 0 ||
        ::close(fd.release()) != 0) {
        const int error = errno;
        ::unlink(path.c_str());
        return fail(path.string() + ": " + ErrnoMessage("cannot write the file", error));
    }
    return {};
}

Result<void> EnsurePrivateDirectory(const fs::path& path, ExistingDirectory existing) {
    if (path.empty()) return fail("cannot create a directory with no name");
    std::error_code made;
    if (path.has_parent_path()) fs::create_directories(path.parent_path(), made);
    if (made) return fail(path.parent_path().string() + ": " + made.message());
    bool created = ::mkdir(path.c_str(), S_IRWXU) == 0;
    if (!created && errno != EEXIST) return fail(path.string() + ": " + std::strerror(errno));
    const UniqueFd fd(::open(path.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    if (fd.get() < 0) return fail(path.string() + " is not a directory, or is a link");
    struct stat info{};
    if (::fstat(fd.get(), &info) != 0 || !S_ISDIR(info.st_mode)) return fail(path.string() + " is not a directory");
    if (!created && existing == ExistingDirectory::kKeepMode) return {};
    if (info.st_uid != ::geteuid()) return fail(path.string() + " belongs to another user");
    if ((info.st_mode & 07777) != S_IRWXU && ::fchmod(fd.get(), S_IRWXU) != 0) {
        return fail(path.string() + ": " + ErrnoMessage("cannot make the directory private", errno));
    }
    return {};
}

}
