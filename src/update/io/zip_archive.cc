// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/update/zip_archive.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <minizip/unzip.h>

#include <algorithm>
#include <array>
#include <cerrno>

#include "nightcap/runtime/text_file.h"
#include "update/io/util.h"
#include "update/io/zip_reader.h"

namespace nightcap::update {
namespace {

constexpr std::size_t kMaximumNameBytes = 64 * 1024;
constexpr std::uint32_t kUnixTypeMask = 0170000;
constexpr std::uint32_t kUnixSymlink = 0120000;

class Archive {
public:
    explicit Archive(unzFile file) : file_(file) {}
    ~Archive() {
        if (file_ != nullptr) unzClose(file_);
    }
    Archive(const Archive&) = delete;
    Archive& operator=(const Archive&) = delete;
    unzFile get() const { return file_; }

private:
    unzFile file_;
};

class CurrentFileStream final : public ZipStream {
public:
    explicit CurrentFileStream(unzFile file) : file_(file) {}

    Result<std::size_t> Read(void* buffer, std::size_t capacity) override {
        const unsigned limit = static_cast<unsigned>(std::min<std::size_t>(capacity, 1U << 20));
        const int count = unzReadCurrentFile(file_, buffer, limit);
        if (count < 0) return fail("cannot decompress the archive entry (code " + std::to_string(count) + ")");
        total_ += static_cast<std::uint64_t>(count);
        if (count == 0 && capacity != 0) finished_ = true;
        return static_cast<std::size_t>(count);
    }

    std::uint64_t total() const { return total_; }
    bool finished() const { return finished_; }

private:
    unzFile file_;
    std::uint64_t total_ = 0;
    bool finished_ = false;
};

}  // namespace

bool IsSafeArchivePath(std::string_view path) {
    if (path.empty() || path.front() == '/') return false;
    if (path.find('\0') != std::string_view::npos || path.find('\\') != std::string_view::npos) return false;
    std::size_t start = 0;
    while (true) {
        const std::size_t slash = path.find('/', start);
        const std::string_view part = path.substr(start, slash == std::string_view::npos ? slash : slash - start);
        if (slash == std::string_view::npos) {
            return !part.empty() && part != "." && part != "..";
        }
        if (part.empty() || part == "." || part == "..") return false;
        start = slash + 1;
        if (start == path.size()) return true;
    }
}

Result<void> ForEachZipEntry(const Path& archive, std::size_t maximum_entries, const ZipWantsContents& wants_contents,
                             const ZipVisitor& visitor, bool allow_symlinks) {
    struct stat info{};
    if (lstat(archive.c_str(), &info) != 0)
        return fail("cannot open archive " + archive.string() + ": " + StrError(errno));
    if (!S_ISREG(info.st_mode)) return fail("archive " + archive.string() + " is not a regular file");
    Archive zip(unzOpen64(archive.c_str()));
    if (zip.get() == nullptr) return fail("cannot read " + archive.string() + " as a zip archive");
    unz_global_info64 global{};
    if (unzGetGlobalInfo64(zip.get(), &global) != UNZ_OK)
        return fail("cannot read the directory of " + archive.string());
    if (global.number_entry > maximum_entries) {
        return fail("archive " + archive.string() + " has too many entries (" + std::to_string(global.number_entry) +
                    ")");
    }
    int status = unzGoToFirstFile(zip.get());
    while (status == UNZ_OK) {
        unz_file_info64 entry_info{};
        if (unzGetCurrentFileInfo64(zip.get(), &entry_info, nullptr, 0, nullptr, 0, nullptr, 0) != UNZ_OK) {
            return fail("cannot read an entry header in " + archive.string());
        }
        if (entry_info.size_filename > kMaximumNameBytes)
            return fail("an entry name in " + archive.string() + " is too long");
        std::string name(entry_info.size_filename, '\0');
        if (unzGetCurrentFileInfo64(zip.get(), &entry_info, name.data(), static_cast<uLong>(name.size()) + 1, nullptr,
                                    0, nullptr, 0) != UNZ_OK) {
            return fail("cannot read an entry name in " + archive.string());
        }
        if (!IsSafeArchivePath(name)) return fail("unsafe path in archive: " + name);
        ZipEntry entry;
        entry.name = name;
        entry.uncompressed_size = entry_info.uncompressed_size;
        entry.directory = name.back() == '/';
        entry.symlink = ((static_cast<std::uint32_t>(entry_info.external_fa) >> 16) & kUnixTypeMask) == kUnixSymlink;
        if (entry.symlink && (!allow_symlinks || entry.directory))
            return fail("archive entry is a symbolic link: " + name);
        if (!wants_contents || !wants_contents(entry)) {
            NIGHTCAP_TRY_VOID(visitor(entry, nullptr));
        } else {
            if (unzOpenCurrentFile(zip.get()) != UNZ_OK) return fail("cannot open archive entry " + name);
            CurrentFileStream stream(zip.get());
            auto visited = visitor(entry, &stream);
            const int closed = unzCloseCurrentFile(zip.get());
            if (!visited) return visited;
            if (closed == UNZ_CRCERROR) return fail("checksum mismatch in archive entry " + name);
            if (closed != UNZ_OK) return fail("cannot finish archive entry " + name);
            if (!stream.finished() || stream.total() != entry.uncompressed_size) {
                return fail("archive entry " + name + " does not match its declared size");
            }
        }
        status = unzGoToNextFile(zip.get());
    }
    if (status != UNZ_END_OF_LIST_OF_FILE) return fail("cannot walk the entries of " + archive.string());
    return {};
}

Result<std::vector<ZipEntry>> ListZipEntries(const std::filesystem::path& archive, std::size_t maximum_entries,
                                             bool allow_symlinks) {
    std::vector<ZipEntry> entries;
    NIGHTCAP_TRY_VOID(ForEachZipEntry(
        archive, maximum_entries, nullptr,
        [&entries](const ZipEntry& entry, ZipStream*) -> Result<void> {
            entries.push_back(entry);
            return {};
        },
        allow_symlinks));
    return entries;
}

Result<void> ExtractZipEntry(const std::filesystem::path& archive, std::string_view entry_name,
                             const std::filesystem::path& destination, std::size_t maximum_bytes) {
    bool found = false;
    bool created = false;
    const auto walked = ForEachZipEntry(
        archive, 100000, [&](const ZipEntry& entry) { return entry.name == entry_name && !entry.directory; },
        [&](const ZipEntry& entry, ZipStream* stream) -> Result<void> {
            if (entry.name != entry_name) return {};
            found = true;
            if (stream == nullptr) return fail("archive entry " + entry.name + " is a directory");
            if (entry.uncompressed_size > maximum_bytes) {
                return fail("archive entry " + entry.name + " is larger than " + std::to_string(maximum_bytes) +
                            " bytes");
            }
            NIGHTCAP_TRY_VOID(MakeDirectories(destination.parent_path(), 0755));
            const int fd = open(destination.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
            if (fd < 0) return fail("cannot create " + destination.string() + ": " + StrError(errno));
            created = true;
            std::array<char, 65536> buffer{};
            std::uint64_t written_total = 0;
            Result<void> outcome;
            while (outcome) {
                auto count = stream->Read(buffer.data(), buffer.size());
                if (!count) {
                    outcome = fail(count.error().message);
                    break;
                }
                if (*count == 0) break;
                written_total += *count;
                if (written_total > maximum_bytes) {
                    outcome =
                        fail("archive entry " + entry.name + " exceeds " + std::to_string(maximum_bytes) + " bytes");
                    break;
                }
                if (!runtime::WriteAll(fd, std::string_view(buffer.data(), *count))) {
                    outcome = fail("cannot write " + destination.string() + ": " + StrError(errno));
                }
            }
            if (outcome && fsync(fd) != 0)
                outcome = fail("cannot sync " + destination.string() + ": " + StrError(errno));
            close(fd);
            return outcome;
        });
    if (!walked) {
        if (created) (void)unlink(destination.c_str());
        return walked;
    }
    if (!found) return fail("archive " + archive.string() + " has no entry " + std::string(entry_name));
    return {};
}

}  // namespace nightcap::update
