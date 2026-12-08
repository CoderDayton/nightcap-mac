// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cctype>
#include <cerrno>
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "nightcap/base/fd.h"
#include "nightcap/base/result.h"
#include "nightcap/runtime/text_file.h"

namespace nightcap::desktop {

inline std::vector<std::string> split(std::string_view text, char separator) {
    std::vector<std::string> parts;
    while (true) {
        const std::size_t end = text.find(separator);
        parts.emplace_back(text.substr(0, end));
        if (end == std::string_view::npos) return parts;
        text.remove_prefix(end + 1);
    }
}

inline std::string_view trim(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.remove_prefix(1);
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.remove_suffix(1);
    return text;
}

// Empty for a missing, unreadable or larger file.
inline std::vector<std::string> read_lines(const std::filesystem::path& path, std::size_t limit) {
    const runtime::TextRead read = runtime::ReadTextFile(path, true, limit);
    if (!read || read.missing || read.text.empty()) return {};
    std::vector<std::string> lines = split(read.text, '\n');
    if (lines.back().empty()) lines.pop_back();
    return lines;
}

// A file mounted over its own path, as Flatpak shares one file into its sandbox.
// The kernel's mount-root flag first: overlayfs gives files and folders different devices without any mount.
inline bool mounted_file(const std::filesystem::path& path) {
#ifdef STATX_ATTR_MOUNT_ROOT
    struct statx info{};
    if (statx(AT_FDCWD, path.c_str(), AT_SYMLINK_NOFOLLOW, STATX_TYPE, &info) != 0) return false;
    if ((info.stx_attributes_mask & STATX_ATTR_MOUNT_ROOT) != 0) {
        return S_ISREG(info.stx_mode) && (info.stx_attributes & STATX_ATTR_MOUNT_ROOT) != 0;
    }
#endif
    struct stat file{};
    struct stat folder{};
    return lstat(path.c_str(), &file) == 0 && S_ISREG(file.st_mode) && stat(path.parent_path().c_str(), &folder) == 0 &&
           file.st_dev != folder.st_dev;
}

// Creates the folder first; the file itself is private to the user. A mounted file can't be replaced, so it is
// rewritten where it is.
inline Result<void> write_file(const std::filesystem::path& path, std::string_view text) {
    if (mounted_file(path)) {
        const UniqueFd fd(open(path.c_str(), O_WRONLY | O_CLOEXEC));
        struct stat info{};
        if (fd.get() < 0 || fstat(fd.get(), &info) != 0)
            return fail(runtime::ErrnoMessage("open " + path.string(), errno));
        // Unlinked: the desktop renamed a new list over it, so a write here would never reach the desktop.
        if (info.st_nlink == 0) {
            return fail(
                "Your desktop changed its default apps since Nightcap started; restart Nightcap to change them here");
        }
        if (ftruncate(fd.get(), 0) != 0 || !runtime::WriteAll(fd.get(), text) || fsync(fd.get()) != 0) {
            return fail(runtime::ErrnoMessage("write " + path.string(), errno));
        }
        return {};
    }
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error) return fail("cannot create " + path.parent_path().string() + ": " + error.message());
    return runtime::AtomicWritePrivate(path, text);
}

}
