// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "update/io/elf_build_id.h"

#include <elf.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <vector>

namespace nightcap::update {
namespace {

constexpr std::uint64_t kMaximumNoteBytes = 1 * kMiB;
constexpr std::size_t kMaximumProgramHeaders = 1024;
constexpr std::size_t kBuildIdBytes = 20;

bool ReadAt(int fd, std::uint64_t offset, void* buffer, std::size_t size) {
    std::size_t done = 0;
    while (done < size) {
        const ssize_t count =
            pread(fd, static_cast<char*>(buffer) + done, size - done, static_cast<off_t>(offset + done));
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return false;
        done += static_cast<std::size_t>(count);
    }
    return true;
}

std::size_t Align4(std::size_t value) { return (value + 3) & ~static_cast<std::size_t>(3); }

}  // namespace

Result<std::string> ReadGnuBuildId(const Path& elf_file) {
    const std::string context = "cannot read the build id of " + elf_file.string() + ": ";
    const int fd = open(elf_file.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return fail(context + StrError(errno));
    struct Closer {
        int fd;
        ~Closer() { close(fd); }
    } closer{fd};
    struct stat info{};
    if (fstat(fd, &info) != 0 || !S_ISREG(info.st_mode)) return fail(context + "not a regular file");
    const std::uint64_t file_size = static_cast<std::uint64_t>(info.st_size);
    Elf64_Ehdr header{};
    if (!ReadAt(fd, 0, &header, sizeof(header))) return fail(context + "file is too short for an ELF header");
    if (std::memcmp(header.e_ident, ELFMAG, SELFMAG) != 0 || header.e_ident[EI_CLASS] != ELFCLASS64 ||
        header.e_ident[EI_DATA] != ELFDATA2LSB) {
        return fail(context + "not a little-endian ELF64 file");
    }
    if (header.e_phentsize != sizeof(Elf64_Phdr) || header.e_phnum == 0 || header.e_phnum > kMaximumProgramHeaders) {
        return fail(context + "unusable program header table");
    }
    const std::uint64_t table_bytes = static_cast<std::uint64_t>(header.e_phnum) * sizeof(Elf64_Phdr);
    if (header.e_phoff > file_size || table_bytes > file_size - header.e_phoff) {
        return fail(context + "program headers lie outside the file");
    }
    std::vector<Elf64_Phdr> headers(header.e_phnum);
    if (!ReadAt(fd, header.e_phoff, headers.data(), table_bytes)) return fail(context + "cannot read program headers");
    for (const Elf64_Phdr& program : headers) {
        if (program.p_type != PT_NOTE) continue;
        if (program.p_filesz > kMaximumNoteBytes || program.p_offset > file_size ||
            program.p_filesz > file_size - program.p_offset) {
            return fail(context + "a note segment lies outside the file");
        }
        std::vector<unsigned char> notes(program.p_filesz);
        if (!notes.empty() && !ReadAt(fd, program.p_offset, notes.data(), notes.size())) {
            return fail(context + "cannot read a note segment");
        }
        std::size_t offset = 0;
        while (notes.size() - offset >= sizeof(Elf64_Nhdr)) {
            Elf64_Nhdr note{};
            std::memcpy(&note, notes.data() + offset, sizeof(note));
            offset += sizeof(note);
            const std::size_t name_size = Align4(note.n_namesz);
            const std::size_t desc_size = Align4(note.n_descsz);
            if (name_size > notes.size() - offset || desc_size > notes.size() - offset - name_size) break;
            const char* name = reinterpret_cast<const char*>(notes.data() + offset);
            const unsigned char* desc = notes.data() + offset + name_size;
            if (note.n_type == NT_GNU_BUILD_ID && note.n_namesz == 4 && std::memcmp(name, "GNU", 4) == 0) {
                if (note.n_descsz != kBuildIdBytes) return fail(context + "the build id is not 20 bytes");
                static constexpr char kHex[] = "0123456789abcdef";
                std::string id;
                for (std::size_t i = 0; i < kBuildIdBytes; ++i) {
                    id.push_back(kHex[desc[i] >> 4]);
                    id.push_back(kHex[desc[i] & 0x0F]);
                }
                return id;
            }
            offset += name_size + desc_size;
        }
    }
    return fail(context + "no GNU build id note");
}

}  // namespace nightcap::update
