// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/runtime/macho_program.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <array>
#include <cstdint>
#include <system_error>

namespace nightcap::runtime {
namespace {

constexpr std::uint32_t kMagic64 = 0xfeedfacf;
constexpr std::uint32_t kFatMagic = 0xcafebabe;
constexpr std::uint32_t kX86_64 = 0x01000007;
constexpr std::uint32_t kExecute = 2;
// Java class files share the universal magic; their version sits where the slice count is.
constexpr std::uint32_t kMaximumSlices = 16;

std::uint32_t Little(const std::uint8_t* p) {
    return std::uint32_t(p[0]) | std::uint32_t(p[1]) << 8 | std::uint32_t(p[2]) << 16 | std::uint32_t(p[3]) << 24;
}

std::uint32_t Big(const std::uint8_t* p) {
    return std::uint32_t(p[0]) << 24 | std::uint32_t(p[1]) << 16 | std::uint32_t(p[2]) << 8 | std::uint32_t(p[3]);
}

template <std::size_t N>
bool ReadAt(int fd, std::uint64_t offset, std::array<std::uint8_t, N>& out) {
    return pread(fd, out.data(), N, static_cast<off_t>(offset)) == static_cast<ssize_t>(N);
}

bool ThinProgramAt(int fd, std::uint64_t offset) {
    std::array<std::uint8_t, 16> header{};
    return ReadAt(fd, offset, header) && Little(&header[0]) == kMagic64 && Little(&header[4]) == kX86_64 &&
           Little(&header[12]) == kExecute;
}

bool ProgramIn(int fd) {
    std::array<std::uint8_t, 8> head{};
    if (!ReadAt(fd, 0, head)) return false;
    if (Big(&head[0]) != kFatMagic) return ThinProgramAt(fd, 0);
    const std::uint32_t count = Big(&head[4]);
    if (count > kMaximumSlices) return false;
    for (std::uint32_t i = 0; i < count; ++i) {
        std::array<std::uint8_t, 20> slice{};
        if (!ReadAt(fd, 8 + 20ull * i, slice)) return false;
        if (Big(&slice[0]) == kX86_64) return ThinProgramAt(fd, Big(&slice[8]));
    }
    return false;
}

}  // namespace

bool IsMachOProgram(const std::filesystem::path& file) {
    const int fd = open(file.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return false;
    const bool program = ProgramIn(fd);
    close(fd);
    return program;
}

void MarkMachOPrograms(const std::filesystem::path& directory) {
    std::error_code error;
    for (std::filesystem::directory_iterator it(directory, error), end; !error && it != end; it.increment(error)) {
        struct stat info{};
        if (lstat(it->path().c_str(), &info) != 0 || !S_ISREG(info.st_mode) || (info.st_mode & S_IXUSR) != 0) continue;
        if (IsMachOProgram(it->path())) (void)chmod(it->path().c_str(), (info.st_mode & 07777) | 0111);
    }
}

}
