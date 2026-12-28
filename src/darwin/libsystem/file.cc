// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Files, directories and descriptors whose Darwin and Linux interfaces
// differ. Layouts and constants come from generated/; what is here is the
// behavior a table cannot express. Paths pass through unchanged.

#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <pty.h>
#include <stdlib.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/statvfs.h>
#include <sys/xattr.h>
#include <unistd.h>
#include <utime.h>

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <new>
#include <string>
#include <vector>

#include "errno.h"
#include "file_overlay.h"
#include "generated/abi.h"
#include "kqueue.h"
#include "open_flags.h"
#include "generated/translate.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

// Darwin callers size path buffers at 1024, not glibc's 4096.
constexpr std::size_t kPathMax = sizeof(abi::statfs::f_mntonname);

int fail_host() {
    store_host_errno();
    return -1;
}

int darwin_open_flags(int host) { return (host & O_ACCMODE) | generated::open_to_darwin(host); }

// O_SHLOCK and O_EXLOCK take a flock(2) lock as part of the open.
int darwin_open(const char* path, int flags, unsigned mode) {
    std::string overlay;
    if ((flags & O_ACCMODE) == O_RDONLY && (flags & abi::DARWIN_O_CREAT) == 0) path = overlay_read_path(path, overlay);
    const int fd = host_call([&] { return ::open(path, host_open_flags(flags), mode); });
    if (fd < 0 || (flags & (abi::DARWIN_O_SHLOCK | abi::DARWIN_O_EXLOCK)) == 0) return fd;
    int operation = flags & abi::DARWIN_O_EXLOCK ? LOCK_EX : LOCK_SH;
    if (flags & abi::DARWIN_O_NONBLOCK) operation |= LOCK_NB;
    if (::flock(fd, operation) != 0) {
        const int saved = errno;
        ::close(fd);
        errno = saved;
        return fail_host();
    }
    return fd;
}

int lock_command(int fd, int host_command, abi::flock* lock) {
    const int type = generated::fcntl_lock_to_host(lock->l_type, -1);
    if (type < 0) return darwin_error(abi::DARWIN_EINVAL);
    struct flock host{};
    host.l_type = static_cast<short>(type);
    host.l_whence = lock->l_whence;
    host.l_start = lock->l_start;
    host.l_len = lock->l_len;
    const int result = host_call([&] { return ::fcntl(fd, host_command, &host); });
    if (result == 0 && host_command == F_GETLK) {
        lock->l_type = static_cast<std::int16_t>(generated::fcntl_lock_to_darwin(host.l_type, abi::DARWIN_F_UNLCK));
        lock->l_whence = host.l_whence;
        lock->l_start = host.l_start;
        lock->l_len = host.l_len;
        lock->l_pid = host.l_pid;
    }
    return result;
}

int get_path(int fd, char* out) {
    char link[32];
    std::snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
    char buffer[PATH_MAX];
    const ssize_t length = host_call([&] { return ::readlink(link, buffer, sizeof buffer); });
    if (length < 0) return -1;
    if (static_cast<std::size_t>(length) >= kPathMax) return darwin_error(abi::DARWIN_ENAMETOOLONG);
    std::memcpy(out, buffer, static_cast<std::size_t>(length));
    out[length] = '\0';
    return 0;
}

struct DarwinFstore {
    std::uint32_t flags;
    std::int32_t posmode;
    std::int64_t offset;
    std::int64_t length;
    std::int64_t bytes_allocated;
};
constexpr int kDarwinPreallocate = 42;
constexpr std::int32_t kFromPhysicalEof = 3;

// Filesystems without fallocate get the space when the file grows, which is
// what the caller's ftruncate does next anyway.
int preallocate(int fd, DarwinFstore* store) {
    if (store == nullptr || store->length < 0) return darwin_error(abi::DARWIN_EINVAL);
    std::int64_t offset = store->offset;
    if (store->posmode == kFromPhysicalEof) {
        struct stat info{};
        if (host_call([&] { return ::fstat(fd, &info); }) != 0) return -1;
        offset += info.st_size;
    }
    store->bytes_allocated = 0;
    if (store->length == 0) return 0;
    if (::fallocate(fd, FALLOC_FL_KEEP_SIZE, offset, store->length) != 0 && errno != EOPNOTSUPP) {
        return darwin_error(to_darwin_errno(errno));
    }
    store->bytes_allocated = store->length;
    return 0;
}

int darwin_fcntl(int fd, int command, long argument) {
    const int int_argument = static_cast<int>(argument);
    switch (command) {
    case kDarwinPreallocate: return preallocate(fd, reinterpret_cast<DarwinFstore*>(argument));
    case abi::DARWIN_F_GETFL: {
        const int flags = host_call([&] { return ::fcntl(fd, F_GETFL); });
        return flags < 0 ? flags : darwin_open_flags(flags);
    }
    case abi::DARWIN_F_SETFL: return host_call([&] { return ::fcntl(fd, F_SETFL, host_open_flags(int_argument)); });
    case abi::DARWIN_F_GETLK:
    case abi::DARWIN_F_SETLK:
    case abi::DARWIN_F_SETLKW:
        return lock_command(fd, generated::fcntl_to_host(command, -1), reinterpret_cast<abi::flock*>(argument));
    case abi::DARWIN_F_FULLFSYNC: return host_call([&] { return ::fsync(fd); });
    case abi::DARWIN_F_BARRIERFSYNC: return host_call([&] { return ::fdatasync(fd); });
    case abi::DARWIN_F_NOCACHE:
    case abi::DARWIN_F_SETNOSIGPIPE:
    case abi::DARWIN_F_GETNOSIGPIPE: return 0;
    case abi::DARWIN_F_GETPATH: return get_path(fd, reinterpret_cast<char*>(argument));
    default: {
        const int host = generated::fcntl_to_host(command, -1);
        if (host < 0) return darwin_error(abi::DARWIN_EINVAL);
        const int result = host_call([&] { return ::fcntl(fd, host, int_argument); });
        if (host == F_DUPFD || host == F_DUPFD_CLOEXEC) share_kqueue(fd, result);
        return result;
    }
    }
}

int darwin_ioctl(int fd, unsigned long request, void* argument) {
    switch (request) {
    case abi::DARWIN_FIOCLEX: return host_call([&] { return ::ioctl(fd, FIOCLEX); });
    case abi::DARWIN_FIONCLEX: return host_call([&] { return ::ioctl(fd, FIONCLEX); });
    case abi::DARWIN_FIONBIO: return host_call([&] { return ::ioctl(fd, FIONBIO, argument); });
    case abi::DARWIN_FIONREAD: return host_call([&] { return ::ioctl(fd, FIONREAD, argument); });
    case abi::DARWIN_TIOCGWINSZ: return host_call([&] { return ::ioctl(fd, TIOCGWINSZ, argument); });
    case abi::DARWIN_TIOCPTYGNAME: {  // a 128-byte name buffer
        const int result = ::ptsname_r(fd, static_cast<char*>(argument), 128);
        return result == 0 ? 0 : darwin_error(to_darwin_errno(result));
    }
    default: return darwin_error(abi::DARWIN_ENOTTY);
    }
}

// Darwin dev_t has an 8-bit major and a 24-bit minor; Linux numbers are 12
// and 20 bits. Both fill 32 bits, so the packing is lossless: the major's top
// 4 bits go into minor bits 20-23, which a Linux minor never uses.
constexpr std::int32_t darwin_dev(std::uint32_t major, std::uint32_t minor) {
    const std::uint32_t high = (major >> 8) & 0xf;
    return static_cast<std::int32_t>(((major & 0xff) << 24) | (high << 20) | (minor & 0xfffff));
}
// NVMe is major 259: it must not collide with major 3 (IDE).
static_assert(darwin_dev(259, 1) != darwin_dev(3, 1));
static_assert(darwin_dev(259, 1) != darwin_dev(3, (1u << 20) | 1));
// Small numbers keep the plain encoding, so Darwin's major()/minor() read them.
static_assert(darwin_dev(8, 17) == static_cast<std::int32_t>((8u << 24) | 17));
static_assert(darwin_dev(0xfff, 0xfffff) == -1);

abi::timespec darwin_time(const statx_timestamp& t) { return {t.tv_sec, t.tv_nsec}; }

int stat_impl(int dirfd, const char* path, int flags, abi::stat* out) {
    struct statx host{};
    const int result = host_call([&] { return ::statx(dirfd, path, flags, STATX_BASIC_STATS | STATX_BTIME, &host); });
    if (result != 0) return result;
    // Darwin's kernel reports a null result buffer as a bad address.
    if (out == nullptr) return darwin_error(abi::DARWIN_EFAULT);
    *out = abi::stat{};
    out->st_dev = darwin_dev(host.stx_dev_major, host.stx_dev_minor);
    out->st_mode = host.stx_mode;
    out->st_nlink = static_cast<std::uint16_t>(std::min<std::uint32_t>(host.stx_nlink, UINT16_MAX));
    out->st_ino = host.stx_ino;
    out->st_uid = host.stx_uid;
    out->st_gid = host.stx_gid;
    out->st_rdev = darwin_dev(host.stx_rdev_major, host.stx_rdev_minor);
    out->st_atimespec = darwin_time(host.stx_atime);
    out->st_mtimespec = darwin_time(host.stx_mtime);
    out->st_ctimespec = darwin_time(host.stx_ctime);
    out->st_birthtimespec = darwin_time(host.stx_mask & STATX_BTIME ? host.stx_btime : host.stx_ctime);
    out->st_size = static_cast<std::int64_t>(host.stx_size);
    out->st_blocks = static_cast<std::int64_t>(host.stx_blocks);
    out->st_blksize = static_cast<std::int32_t>(host.stx_blksize);
    return 0;
}

int darwin_stat(const char* path, abi::stat* out) {
    std::string overlay;
    return stat_impl(AT_FDCWD, overlay_read_path(path, overlay), 0, out);
}
int darwin_lstat(const char* path, abi::stat* out) {
    std::string overlay;
    return stat_impl(AT_FDCWD, overlay_read_path(path, overlay), AT_SYMLINK_NOFOLLOW, out);
}
int darwin_fstat(int fd, abi::stat* out) { return stat_impl(fd, "", AT_EMPTY_PATH, out); }

const char* filesystem_name(long magic) {
    switch (static_cast<unsigned long>(magic)) {
    case 0xef53: return "ext4";
    case 0x9123683e: return "btrfs";
    case 0x58465342: return "xfs";
    case 0x01021994: return "tmpfs";
    case 0x2fc12fc1: return "zfs";
    case 0xf2f52010: return "f2fs";
    case 0x6969: return "nfs";
    case 0xff534d42: return "smbfs";
    case 0x65735546: return "fuse";
    case 0x4d44: return "msdos";
    case 0x794c7630: return "overlay";
    default: return "unknown";
    }
}

bool is_network(long magic) {
    const auto m = static_cast<unsigned long>(magic);
    return m == 0x6969 || m == 0xff534d42 || m == 0xfe534d42 || m == 0x65735546;
}

// Mount names are left empty: Linux statfs does not report them.
void fill_statfs(const struct statfs& host, abi::statfs* out) {
    *out = abi::statfs{};
    out->f_bsize = static_cast<std::uint32_t>(host.f_frsize != 0 ? host.f_frsize : host.f_bsize);
    out->f_iosize = static_cast<std::int32_t>(host.f_bsize);
    out->f_blocks = host.f_blocks;
    out->f_bfree = host.f_bfree;
    out->f_bavail = host.f_bavail;
    out->f_files = host.f_files;
    out->f_ffree = host.f_ffree;
    std::memcpy(&out->f_fsid, &host.f_fsid, sizeof out->f_fsid);
    out->f_type = static_cast<std::uint32_t>(host.f_type);
    const auto flag = [&](long host_bit, int darwin_bit) {
        if (host.f_flags & host_bit) out->f_flags |= static_cast<std::uint32_t>(darwin_bit);
    };
    flag(ST_RDONLY, abi::DARWIN_MNT_RDONLY);
    flag(ST_NOEXEC, abi::DARWIN_MNT_NOEXEC);
    flag(ST_NOSUID, abi::DARWIN_MNT_NOSUID);
    flag(ST_NODEV, abi::DARWIN_MNT_NODEV);
    if (!is_network(host.f_type)) out->f_flags |= abi::DARWIN_MNT_LOCAL;
    std::strncpy(out->f_fstypename, filesystem_name(host.f_type), sizeof out->f_fstypename - 1);
}

int darwin_statfs(const char* path, abi::statfs* out) {
    struct statfs host{};
    const int result = host_call([&] { return ::statfs(path, &host); });
    if (result == 0) fill_statfs(host, out);
    return result;
}

int darwin_fstatfs(int fd, abi::statfs* out) {
    struct statfs host{};
    const int result = host_call([&] { return ::fstatfs(fd, &host); });
    if (result == 0 && out == nullptr) return darwin_error(abi::DARWIN_EFAULT);
    if (result == 0) fill_statfs(host, out);
    return result;
}

struct DarwinDir {
    ::DIR* host;
    abi::dirent entry;
};

// d_type values match Linux.
void fill_dirent(const dirent& host, abi::dirent* out) {
    const std::size_t length = std::min(std::strlen(host.d_name), sizeof out->d_name - 1);
    out->d_ino = host.d_ino;
    out->d_seekoff = static_cast<std::uint64_t>(host.d_off);
    out->d_namlen = static_cast<std::uint16_t>(length);
    out->d_reclen = static_cast<std::uint16_t>((offsetof(abi::dirent, d_name) + length + 1 + 7) & ~std::size_t{7});
    out->d_type = host.d_type;
    std::memcpy(out->d_name, host.d_name, length);
    out->d_name[length] = '\0';
}

// Darwin opens the path straight away; glibc reads it first.
DarwinDir* darwin_opendir(const char* path) {
    if (path == nullptr) return darwin_error(abi::DARWIN_EFAULT), nullptr;
    errno = 0;
    ::DIR* host = ::opendir(path);
    if (host == nullptr) {
        store_host_errno();
        return nullptr;
    }
    auto* dir = new (std::nothrow) DarwinDir{host, {}};
    if (dir == nullptr) {
        ::closedir(host);
        darwin_error(abi::DARWIN_ENOMEM);
    }
    return dir;
}

// Returns nullptr at the end without touching errno, as callers expect.
abi::dirent* darwin_readdir(DarwinDir* dir) {
    const int saved = errno;
    errno = 0;
    const dirent* host = ::readdir(dir->host);
    if (host == nullptr) {
        if (errno != 0) store_host_errno();
        errno = saved;
        return nullptr;
    }
    errno = saved;
    fill_dirent(*host, &dir->entry);
    return &dir->entry;
}

int darwin_readdir_r(DarwinDir* dir, abi::dirent* entry, abi::dirent** result) {
    errno = 0;
    const dirent* host = ::readdir(dir->host);
    if (host == nullptr) {
        *result = nullptr;
        return to_darwin_errno(errno);
    }
    fill_dirent(*host, entry);
    *result = entry;
    return 0;
}

int darwin_closedir(DarwinDir* dir) {
    if (dir == nullptr) return darwin_error(abi::DARWIN_EBADF);
    const int result = host_call([&] { return ::closedir(dir->host); });
    delete dir;
    return result;
}

int darwin_dirfd(DarwinDir* dir) { return ::dirfd(dir->host); }

int darwin_scandir(const char* path, abi::dirent*** out, int (*select)(const abi::dirent*),
                   int (*compare)(const abi::dirent**, const abi::dirent**)) {
    DarwinDir* dir = darwin_opendir(path);
    if (dir == nullptr) return -1;
    std::vector<abi::dirent*> entries;
    const auto release = [&entries] {
        for (abi::dirent* e : entries) std::free(e);
    };
    // Reads the host stream directly: darwin_readdir cannot tell an error from the end.
    for (;;) {
        errno = 0;
        const dirent* host = ::readdir(dir->host);
        if (host == nullptr) {
            if (errno == 0) break;
            const int saved = errno;
            release();
            darwin_closedir(dir);
            errno = saved;
            return fail_host();
        }
        fill_dirent(*host, &dir->entry);
        const abi::dirent* entry = &dir->entry;
        if (select != nullptr && select(entry) == 0) continue;
        auto* copy = static_cast<abi::dirent*>(std::malloc(sizeof(abi::dirent)));
        if (copy == nullptr) {
            release();
            darwin_closedir(dir);
            return darwin_error(abi::DARWIN_ENOMEM);
        }
        std::memcpy(copy, entry, sizeof *copy);
        entries.push_back(copy);
    }
    darwin_closedir(dir);
    if (compare != nullptr) {
        std::sort(entries.begin(), entries.end(),
                  [compare](const abi::dirent* a, const abi::dirent* b) { return compare(&a, &b) < 0; });
    }
    auto** list = static_cast<abi::dirent**>(std::malloc(std::max<std::size_t>(entries.size(), 1) * sizeof(void*)));
    if (list == nullptr) {
        release();
        return darwin_error(abi::DARWIN_ENOMEM);
    }
    std::copy(entries.begin(), entries.end(), list);
    *out = list;
    return static_cast<int>(entries.size());
}

// glibc's realpath may write up to 4096 bytes into the caller's buffer.
char* darwin_realpath(const char* path, char* resolved) {
    errno = 0;
    char* full = ::realpath(path, nullptr);
    if (full == nullptr) {
        store_host_errno();
        return nullptr;
    }
    if (resolved == nullptr) return full;
    const std::size_t length = std::strlen(full);
    if (length >= kPathMax) {
        std::free(full);
        darwin_error(abi::DARWIN_ENAMETOOLONG);
        return nullptr;
    }
    std::memcpy(resolved, full, length + 1);
    std::free(full);
    return resolved;
}

long darwin_pathconf(const char* path, int name) {
    const int host = generated::pathconf_to_host(name, -1);
    if (host < 0) return darwin_error(abi::DARWIN_EINVAL);
    const long result = host_call([&] { return ::pathconf(path, host); });
    const bool path_max = name == abi::DARWIN__PC_PATH_MAX;
    return path_max && result > static_cast<long>(kPathMax) ? static_cast<long>(kPathMax) : result;
}

int darwin_fchmodat(int dirfd, const char* path, mode_t mode, int flags) {
    const int host_dirfd = dirfd == abi::DARWIN_AT_FDCWD ? AT_FDCWD : dirfd;
    const int host_flags = flags & abi::DARWIN_AT_SYMLINK_NOFOLLOW ? AT_SYMLINK_NOFOLLOW : 0;
    return host_call([&] { return ::fchmodat(host_dirfd, path, mode, host_flags); });
}

off_t darwin_lseek(int fd, off_t offset, int whence) {
    const int host = generated::seek_to_host(whence, -1);
    if (host < 0) return darwin_error(abi::DARWIN_EINVAL);
    return host_call([&] { return ::lseek(fd, offset, host); });
}

// The 4 bytes after tv_usec are padding the caller may not have initialized.
const timespec* to_timespecs(const abi::timeval* times, timespec* out) {
    if (times == nullptr) return nullptr;
    for (int i = 0; i < 2; ++i) out[i] = {times[i].tv_sec, static_cast<long>(times[i].tv_usec) * 1000};
    return out;
}

int darwin_utimes(const char* path, const abi::timeval* times) {
    timespec converted[2];
    return host_call([&] { return ::utimensat(AT_FDCWD, path, to_timespecs(times, converted), 0); });
}

int darwin_lutimes(const char* path, const abi::timeval* times) {
    timespec converted[2];
    return host_call([&] { return ::utimensat(AT_FDCWD, path, to_timespecs(times, converted), AT_SYMLINK_NOFOLLOW); });
}

int darwin_futimes(int fd, const abi::timeval* times) {
    timespec converted[2];
    return host_call([&] { return ::futimens(fd, to_timespecs(times, converted)); });
}

// Darwin's nfds_t is 32 bits; the caller leaves the register's high half undefined.
int darwin_poll(abi::pollfd* fds, std::uint32_t count, int timeout) {
    pollfd small[16];
    std::vector<pollfd> large;
    pollfd* host = small;
    if (count > std::size(small)) {
        large.resize(count);
        host = large.data();
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        host[i] = {fds[i].fd, static_cast<short>(generated::poll_to_host(fds[i].events)), 0};
    }
    const int result = host_call([&] { return ::poll(host, count, timeout); });
    if (result >= 0) {
        for (std::uint32_t i = 0; i < count; ++i) {
            fds[i].revents = static_cast<std::int16_t>(generated::poll_to_darwin(host[i].revents));
        }
    }
    return result;
}

// fd_set has the same bit layout on both.
int darwin_select(int count, fd_set* read, fd_set* write, fd_set* error, abi::timeval* timeout) {
    timeval host{};
    if (timeout != nullptr) host = {timeout->tv_sec, timeout->tv_usec};
    return host_call([&] { return ::select(count, read, write, error, timeout != nullptr ? &host : nullptr); });
}

// Darwin attribute names have no namespace; Linux needs one.
std::string host_xattr_name(const char* name) { return std::string("user.") + name; }

// Linux reports a missing attribute as ENODATA; Darwin as ENOATTR.
long xattr_result(long result) {
    if (result >= 0) return result;
    return darwin_error(errno == ENODATA ? abi::DARWIN_ENOATTR : to_darwin_errno(errno));
}

ssize_t darwin_getxattr(const char* path, const char* name, void* value, std::size_t size, std::uint32_t, int options) {
    // Darwin looks the path up before it reads the name.
    if (name == nullptr) {
        if (path == nullptr) return darwin_error(abi::DARWIN_EFAULT);
        struct stat found{};
        errno = 0;
        const int looked = options & abi::DARWIN_XATTR_NOFOLLOW ? ::lstat(path, &found) : ::stat(path, &found);
        if (looked != 0) return xattr_result(looked);
        return darwin_error(abi::DARWIN_EFAULT);
    }
    const std::string host_name = host_xattr_name(name);
    errno = 0;
    const ssize_t result = options & abi::DARWIN_XATTR_NOFOLLOW ? ::lgetxattr(path, host_name.c_str(), value, size)
                                                                : ::getxattr(path, host_name.c_str(), value, size);
    return xattr_result(result);
}

int darwin_setxattr(const char* path, const char* name, const void* value, std::size_t size, std::uint32_t,
                    int options) {
    if (name == nullptr) return darwin_error(abi::DARWIN_EFAULT);
    const std::string host_name = host_xattr_name(name);
    const int flags = generated::xattr_to_host(options);
    errno = 0;
    const int result = options & abi::DARWIN_XATTR_NOFOLLOW ? ::lsetxattr(path, host_name.c_str(), value, size, flags)
                                                            : ::setxattr(path, host_name.c_str(), value, size, flags);
    return static_cast<int>(xattr_result(result));
}

int darwin_removexattr(const char* path, const char* name, int options) {
    if (name == nullptr) return darwin_error(abi::DARWIN_EFAULT);
    const std::string host_name = host_xattr_name(name);
    errno = 0;
    const int result = options & abi::DARWIN_XATTR_NOFOLLOW ? ::lremovexattr(path, host_name.c_str())
                                                            : ::removexattr(path, host_name.c_str());
    return static_cast<int>(xattr_result(result));
}

int darwin_fsctl(const char*, unsigned long, void*, unsigned) { return darwin_error(abi::DARWIN_ENOTSUP); }

// Darwin's UTIME_NOW and UTIME_OMIT are -1 and -2.
int darwin_futimens(int fd, const abi::timespec* times) {
    timespec host[2];
    for (int i = 0; times != nullptr && i < 2; ++i) {
        const std::int64_t ns = times[i].tv_nsec;
        host[i] = {times[i].tv_sec, ns == -1 ? UTIME_NOW : ns == -2 ? UTIME_OMIT : static_cast<long>(ns)};
    }
    return host_call([&] { return ::futimens(fd, times != nullptr ? host : nullptr); });
}

int darwin_renameatx_np(int from_dir, const char* from, int to_dir, const char* to, std::uint32_t flags) {
    constexpr std::uint32_t kSeclude = 0x1, kSwap = 0x2, kExcl = 0x4;
    if ((flags & ~(kSeclude | kSwap | kExcl)) != 0 || (flags & (kSwap | kExcl)) == (kSwap | kExcl)) {
        return darwin_error(abi::DARWIN_EINVAL);
    }
    const unsigned host = (flags & kSwap ? RENAME_EXCHANGE : 0) | (flags & kExcl ? RENAME_NOREPLACE : 0);
    const int host_from = from_dir == abi::DARWIN_AT_FDCWD ? AT_FDCWD : from_dir;
    const int host_to = to_dir == abi::DARWIN_AT_FDCWD ? AT_FDCWD : to_dir;
    return host_call([&] {
        const int result = ::renameat2(host_from, from, host_to, to, host);
        // NFS and many FUSE mounts refuse the flags with EINVAL. Callers rename plainly after ENOTSUP only.
        if (result != 0 && host != 0 && errno == EINVAL) errno = EOPNOTSUPP;
        return result;
    });
}

// Whole-file copy from offset 0; copy_file_range shares extents where the
// filesystem can (btrfs, XFS), the closest thing to an APFS clone. Sets errno.
bool copy_contents(int from, int to) {
    off_t in = 0, out = 0;
    for (;;) {
        const ssize_t moved = ::copy_file_range(from, &in, to, &out, std::size_t{1} << 30, 0);
        if (moved > 0) continue;
        if (moved == 0) return ::ftruncate(to, out) == 0;
        if (errno == EINTR) continue;
        if (errno != EXDEV && errno != ENOSYS && errno != EINVAL && errno != EOPNOTSUPP) return false;
        break;
    }
    char buffer[1 << 16];
    for (;;) {
        const ssize_t got = ::pread(from, buffer, sizeof buffer, in);
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) return false;
        if (got == 0) return ::ftruncate(to, out) == 0;
        for (ssize_t done = 0; done < got;) {
            const ssize_t put = ::pwrite(to, buffer + done, static_cast<std::size_t>(got - done), out);
            if (put < 0 && errno == EINTR) continue;
            if (put < 0) return false;
            done += put;
            out += put;
        }
        in += got;
    }
}

bool copy_stat(int to, const struct stat& info) {
    const timespec times[2] = {info.st_atim, info.st_mtim};
    return ::fchmod(to, info.st_mode & 07777) == 0 && ::futimens(to, times) == 0;
}

bool copy_xattrs(int from, int to) {
    const ssize_t size = ::flistxattr(from, nullptr, 0);
    if (size <= 0) return size == 0 || errno == ENOTSUP;
    std::vector<char> names(static_cast<std::size_t>(size));
    const ssize_t listed = ::flistxattr(from, names.data(), names.size());
    if (listed < 0) return false;
    std::vector<char> value;
    for (const char* name = names.data(); name < names.data() + listed; name += std::strlen(name) + 1) {
        if (std::strncmp(name, "user.", 5) != 0) continue;
        const ssize_t length = ::fgetxattr(from, name, nullptr, 0);
        if (length < 0) return false;
        value.resize(static_cast<std::size_t>(length));
        if (::fgetxattr(from, name, value.data(), value.size()) != length) return false;
        if (::fsetxattr(to, name, value.data(), value.size(), 0) != 0) return false;
    }
    return true;
}

int darwin_fcopyfile(int from, int to, void*, std::uint32_t flags) {
    constexpr std::uint32_t kStat = 1u << 1, kXattr = 1u << 2, kData = 1u << 3;
    return host_call([&] {
        struct stat info{};
        if (::fstat(from, &info) != 0) return -1;
        if ((flags & kData) && !copy_contents(from, to)) return -1;
        if ((flags & kXattr) && !copy_xattrs(from, to)) return -1;
        if ((flags & kStat) && !copy_stat(to, info)) return -1;
        return 0;
    });
}

// A copy with the source's mode, times and attributes. Directories get
// ENOTSUP, which is what a volume without clones answers on Darwin.
int darwin_clonefile(const char* source, const char* dest, std::uint32_t flags) {
    constexpr std::uint32_t kNoFollow = 0x1, kKnown = 0x7;
    if ((flags & ~kKnown) != 0) return darwin_error(abi::DARWIN_EINVAL);
    return host_call([&] {
        struct stat info{};
        if ((flags & kNoFollow ? ::lstat(source, &info) : ::stat(source, &info)) != 0) return -1;
        if (S_ISLNK(info.st_mode)) {
            std::vector<char> target(static_cast<std::size_t>(info.st_size) + 1);
            const ssize_t length = ::readlink(source, target.data(), target.size() - 1);
            if (length < 0) return -1;
            target[static_cast<std::size_t>(length)] = '\0';
            return ::symlink(target.data(), dest);
        }
        if (!S_ISREG(info.st_mode)) {
            errno = ENOTSUP;
            return -1;
        }
        const int from = ::open(source, O_RDONLY | O_CLOEXEC);
        if (from < 0) return -1;
        // Linux sets attributes only on a file its owner can write; copy_stat sets the real mode last.
        const int to = ::open(dest, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, (info.st_mode & 0777) | S_IWUSR);
        bool ok = to >= 0 && copy_contents(from, to) && copy_xattrs(from, to) && copy_stat(to, info);
        int error = errno;
        ::close(from);
        if (to >= 0) {
            if (::close(to) != 0 && ok) {
                ok = false;
                error = errno;
            }
            if (!ok) ::unlink(dest);
        }
        errno = error;
        return ok ? 0 : -1;
    });
}

}  // namespace

void register_file(loader::HostLibrary& library) {
    define(library, "_open", &darwin_open);
    define(library, "_futimens", &darwin_futimens);
    define(library, "_renameatx_np", &darwin_renameatx_np);
    define(library, "_fcopyfile", &darwin_fcopyfile);
    define(library, "_clonefile", &darwin_clonefile);
    define(library, "_lseek", &darwin_lseek);
    define(library, "_fcntl", &darwin_fcntl);
    define(library, "_ioctl", &darwin_ioctl);
    define(library, "_poll", &darwin_poll);
    define(library, "_select$1050", &darwin_select);
    define(library, "_select$DARWIN_EXTSN", &darwin_select);

    define(library, "_stat$INODE64", &darwin_stat);
    define(library, "_lstat$INODE64", &darwin_lstat);
    define(library, "_fstat$INODE64", &darwin_fstat);
    define(library, "_statfs$INODE64", &darwin_statfs);
    define(library, "_fstatfs$INODE64", &darwin_fstatfs);

    define(library, "_opendir$INODE64", &darwin_opendir);
    define(library, "_readdir$INODE64", &darwin_readdir);
    define(library, "_readdir_r$INODE64", &darwin_readdir_r);
    define(library, "_closedir", &darwin_closedir);
    define(library, "_dirfd", &darwin_dirfd);
    define(library, "_scandir$INODE64", &darwin_scandir);

    define(library, "_fchmodat", &darwin_fchmodat);
    define(library, "_realpath$DARWIN_EXTSN", &darwin_realpath);
    define(library, "_pathconf", &darwin_pathconf);
    define(library, "_utime", &ErrnoCall<&::utime>::call);
    define(library, "_utimes", &darwin_utimes);
    define(library, "_lutimes", &darwin_lutimes);
    define(library, "_futimes", &darwin_futimes);
    define(library, "_getxattr", &darwin_getxattr);
    define(library, "_setxattr", &darwin_setxattr);
    define(library, "_removexattr", &darwin_removexattr);
    define(library, "_fsctl", &darwin_fsctl);
}

}  // namespace nightcap::darwin
