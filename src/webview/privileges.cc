// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "privileges.h"

#include <fcntl.h>
#include <linux/capability.h>
#include <sched.h>
#include <sys/mount.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <sys/xattr.h>
#include <unistd.h>

#include <cerrno>
#include <string>

namespace nightcap::webview {
namespace {

bool write_file(const char* path, const std::string& text) {
    const int fd = ::open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return false;
    const bool ok = ::write(fd, text.data(), text.size()) == static_cast<ssize_t>(text.size());
    const int error = errno;
    ::close(fd);
    errno = error;
    return ok;
}

// A remount in a user namespace must repeat the flags the mount already has.
unsigned long kept_flags(const char* path) {
    struct statvfs mount{};
    if (::statvfs(path, &mount) != 0) return 0;
    unsigned long flags = 0;
    if ((mount.f_flag & ST_RDONLY) != 0) flags |= MS_RDONLY;
    if ((mount.f_flag & ST_NODEV) != 0) flags |= MS_NODEV;
    if ((mount.f_flag & ST_NOEXEC) != 0) flags |= MS_NOEXEC;
    if ((mount.f_flag & ST_NOATIME) != 0) flags |= MS_NOATIME;
    if ((mount.f_flag & ST_NODIRATIME) != 0) flags |= MS_NODIRATIME;
    if ((mount.f_flag & ST_RELATIME) != 0) flags |= MS_RELATIME;
    return flags;
}

// The kernel ignores a file's capabilities on a nosuid mount.
bool ignore_file_capabilities(const char* path) {
    const std::string uid = std::to_string(::geteuid()), gid = std::to_string(::getegid());
    return ::unshare(CLONE_NEWUSER | CLONE_NEWNS) == 0 && write_file("/proc/self/setgroups", "deny") &&
           write_file("/proc/self/uid_map", uid + " " + uid + " 1") &&
           write_file("/proc/self/gid_map", gid + " " + gid + " 1") &&
           ::mount(nullptr, "/", nullptr, MS_REC | MS_SLAVE, nullptr) == 0 &&
           ::mount(path, path, nullptr, MS_BIND, nullptr) == 0 &&
           ::mount(nullptr, path, nullptr, MS_BIND | MS_REMOUNT | MS_NOSUID | kept_flags(path), nullptr) == 0;
}

bool drop_own_capabilities() {
    __user_cap_header_struct header{_LINUX_CAPABILITY_VERSION_3, 0};
    // The kernel takes a capability out of the ambient set once it is neither permitted nor inheritable.
    const __user_cap_data_struct none[_LINUX_CAPABILITY_U32S_3]{};
    return ::syscall(SYS_capset, &header, none) == 0;
}

}

bool shed_capabilities(const char* bubblewrap) {
    if (::geteuid() == 0) return true;
    const bool granted = ::getxattr(bubblewrap, "security.capability", nullptr, 0) > 0;
    const bool ignored = !granted || ignore_file_capabilities(bubblewrap);
    const int error = errno;
    if (!drop_own_capabilities()) return false;
    errno = error;
    return ignored;
}

}
