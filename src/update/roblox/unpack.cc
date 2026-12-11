// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "update/roblox/unpack.h"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <span>

#include "nightcap/macho/image.h"
#include "nightcap/runtime/macho_program.h"
#include "nightcap/runtime/text_file.h"
#include "update/io/atomic_file.h"
#include "update/io/tree_hash.h"
#include "update/io/zip_reader.h"

namespace nightcap::update {
namespace {

constexpr std::size_t kMaximumLinkBytes = 1024;

struct Link {
    std::string relative;
    std::string target;
};

// A Mac framework's links: relative, never upward, and held inside a .framework folder, so they cannot leave it.
Result<void> CheckFrameworkLink(const std::string& relative, const std::string& target) {
    const std::string where = "the archive link " + relative + " -> " + target;
    if (target.size() > kMaximumLinkBytes || !IsSafeArchivePath(target)) {
        return fail(where + " is not a safe relative path");
    }
    for (const Path& part : Path(relative).parent_path()) {
        if (part.extension() == ".framework") return {};
    }
    return fail(where + " is not inside a framework");
}

Result<void> MakeLink(const Path& app, const Link& link) {
    const Path destination = app / link.relative;
    const Path parent = destination.parent_path();
    NIGHTCAP_TRY_VOID(MakeDirectories(parent, 0755));
    std::error_code error;
    const Path resolved = std::filesystem::canonical(parent, error);
    std::error_code app_error;
    const Path expected =
        (std::filesystem::canonical(app, app_error) / Path(link.relative).parent_path()).lexically_normal();
    if (error || app_error || resolved != expected) {
        return fail("the archive link " + link.relative + " sits under another link");
    }
    if (symlink(link.target.c_str(), destination.c_str()) != 0) {
        return fail("cannot create the link " + destination.string() + ": " + StrError(errno));
    }
    return {};
}

class Mapping {
public:
    ~Mapping() {
        if (data_ != nullptr) munmap(data_, size_);
    }
    Result<std::span<const std::byte>> Map(const Path& file) {
        const int fd = open(file.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
        if (fd < 0) return fail("cannot open " + file.string() + ": " + StrError(errno));
        struct stat info{};
        if (fstat(fd, &info) != 0 || !S_ISREG(info.st_mode) || info.st_size <= 0) {
            close(fd);
            return fail(file.string() + " is not a usable regular file");
        }
        size_ = static_cast<std::size_t>(info.st_size);
        void* data = mmap(nullptr, size_, PROT_READ, MAP_PRIVATE, fd, 0);
        close(fd);
        if (data == MAP_FAILED) return fail("cannot map " + file.string() + ": " + StrError(errno));
        data_ = data;
        return std::span<const std::byte>(static_cast<const std::byte*>(data_), size_);
    }

private:
    void* data_ = nullptr;
    std::size_t size_ = 0;
};

Result<std::string> ReadMachOUuid(const Path& executable) {
    Mapping mapping;
    NIGHTCAP_TRY(bytes, mapping.Map(executable));
    const std::string where = "the Roblox executable is not a usable x86_64 Mach-O: ";
    auto slice = macho::select_slice(bytes, macho::CpuType::kX86_64);
    if (!slice) return fail(where + slice.error().message);
    auto image = macho::parse_image(*slice);
    if (!image) return fail(where + image.error().message);
    if (image->file_type != macho::FileType::kExecute) return fail(where + "it is not an executable image");
    if (!image->entry_point) return fail(where + "it has no entry point");
    if (!image->uuid) return fail(where + "it has no LC_UUID");
    static constexpr char kHex[] = "0123456789abcdef";
    std::string uuid;
    for (const std::uint8_t byte : *image->uuid) {
        uuid.push_back(kHex[byte >> 4]);
        uuid.push_back(kHex[byte & 0x0F]);
    }
    return uuid;
}

Result<void> ExtractAll(const UnpackRequest& request, TreeHashBuilder* builder) {
    const ClientKind& kind = *request.kind;
    const Path app = request.target_dir / kind.app;
    const std::size_t prefix = kind.app.size() + 1;
    NIGHTCAP_TRY_VOID(MakeDirectories(app, 0755));
    std::size_t index = 0;
    std::vector<Link> links;
    auto walked = ForEachZipEntry(
        request.archive, kMaximumArchiveEntries, [](const ZipEntry& entry) { return !entry.directory; },
        [&](const ZipEntry& entry, ZipStream* stream) -> Result<void> {
            const std::string relative = entry.name.substr(std::min(entry.name.size(), prefix));
            if (entry.directory) {
                return MakeDirectories(app / relative, 0755);
            }
            if (entry.symlink) {
                if (entry.uncompressed_size > kMaximumLinkBytes)
                    return fail("the archive link " + entry.name + " is too long");
                std::string target;
                std::array<char, kMaximumLinkBytes + 1> buffer{};
                while (true) {
                    NIGHTCAP_TRY(count, stream->Read(buffer.data(), buffer.size()));
                    if (count == 0) break;
                    if (target.size() + count > kMaximumLinkBytes)
                        return fail("the archive link " + entry.name + " is too long");
                    target.append(buffer.data(), count);
                }
                NIGHTCAP_TRY_VOID(CheckFrameworkLink(relative, target));
                links.push_back({relative, std::move(target)});
                return {};
            }
            if (FaultAt("extract.file:" + std::to_string(index++)))
                return fail("injected failure extracting " + entry.name);
            const Path destination = app / relative;
            NIGHTCAP_TRY_VOID(MakeDirectories(destination.parent_path(), 0755));
            const int fd = open(destination.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
            if (fd < 0) return fail("cannot create " + destination.string() + ": " + StrError(errno));
            struct Closer {
                int fd;
                ~Closer() { close(fd); }
            } closer{fd};
            Sha256 hash;
            std::array<char, 65536> buffer{};
            while (true) {
                NIGHTCAP_TRY(count, stream->Read(buffer.data(), buffer.size()));
                if (count == 0) break;
                hash.Update(buffer.data(), count);
                if (!runtime::WriteAll(fd, std::string_view(buffer.data(), count))) {
                    return fail("cannot write " + destination.string() + ": " + StrError(errno));
                }
            }
            if (fsync(fd) != 0) return fail("cannot sync " + destination.string() + ": " + StrError(errno));
            builder->Add(relative, hash.FinishHex());
            return {};
        },
        kind.framework_links);
    if (!walked) return walked;
    // Every real file is written before any link exists, so nothing is ever written through one.
    for (Link& link : links) {
        NIGHTCAP_TRY_VOID(MakeLink(app, link));
        builder->Add(std::move(link.relative), SymlinkDigest(link.target));
    }
    return {};
}

Result<void> Seal(const Path& root) {
    std::vector<Path> directories;
    std::error_code error;
    for (std::filesystem::recursive_directory_iterator it(root, error), end; !error && it != end; it.increment(error)) {
        const std::filesystem::file_type type = it->symlink_status(error).type();
        if (type == std::filesystem::file_type::directory) {
            directories.push_back(it->path());
        } else if (type == std::filesystem::file_type::regular &&
                   chmod(it->path().c_str(), runtime::IsMachOProgram(it->path()) ? 0555 : 0444) != 0) {
            return fail("cannot set the mode of " + it->path().string() + ": " + StrError(errno));
        }
    }
    if (error) return fail("cannot walk " + root.string() + ": " + error.message());
    directories.push_back(root);
    std::sort(directories.begin(), directories.end(), [](const Path& a, const Path& b) {
        return std::distance(a.begin(), a.end()) > std::distance(b.begin(), b.end());
    });
    for (const Path& directory : directories) {
        NIGHTCAP_TRY_VOID(SyncDirectory(directory));
        if (chmod(directory.c_str(), 0555) != 0) {
            return fail("cannot set the mode of " + directory.string() + ": " + StrError(errno));
        }
    }
    return {};
}

}  // namespace

Result<std::string> PlistString(std::string_view plist, std::string_view key) {
    const std::string marker = "<key>" + std::string(key) + "</key>";
    const std::size_t at = plist.find(marker);
    if (at == std::string_view::npos) return fail("Info.plist has no " + std::string(key));
    std::size_t position = at + marker.size();
    while (position < plist.size() &&
           (plist[position] == ' ' || plist[position] == '\t' || plist[position] == '\n' || plist[position] == '\r')) {
        ++position;
    }
    constexpr std::string_view kOpen = "<string>";
    if (plist.substr(position, kOpen.size()) != kOpen)
        return fail("Info.plist " + std::string(key) + " is not a string");
    position += kOpen.size();
    const std::size_t end = plist.find("</string>", position);
    if (end == std::string_view::npos) return fail("Info.plist " + std::string(key) + " is not terminated");
    return std::string(plist.substr(position, end - position));
}

Result<PayloadMetadata> UnpackClientArchive(const UnpackRequest& request) {
    const ClientKind& kind = *request.kind;
    const std::string prefix = std::string(kind.app) + "/";
    NIGHTCAP_TRY(entries, ListZipEntries(request.archive, kMaximumArchiveEntries, kind.framework_links));
    std::uint64_t total = 0;
    for (const ZipEntry& entry : entries) {
        if (entry.name.rfind(prefix, 0) != 0 && entry.name + "/" != prefix) {
            return fail("the archive entry " + entry.name + " is outside " + std::string(kind.app));
        }
        total += entry.uncompressed_size;
        if (total > kMaximumUnpackedBytes) return fail("the archive unpacks to more than 2 GiB");
    }
    NIGHTCAP_TRY_VOID(RequireFreeSpace(request.target_dir, total + 64 * kMiB));

    TreeHashBuilder builder;
    NIGHTCAP_TRY_VOID(ExtractAll(request, &builder));
    const Path app = request.target_dir / kind.app;
    const std::string downloaded = "downloaded " + std::string(kind.display);

    NIGHTCAP_TRY_IN(plist, ReadFileBounded(app / "Contents" / "Info.plist", kPayloadMetadataLimit), downloaded);
    if (plist.find("<plist") == std::string::npos) return fail(downloaded + ": Info.plist is not an XML plist");
    NIGHTCAP_TRY(bundle_executable, PlistString(plist, "CFBundleExecutable"));
    NIGHTCAP_TRY(bundle_version, PlistString(plist, "CFBundleShortVersionString"));
    if (bundle_executable != kind.executable) {
        return fail(downloaded + " does not run " + std::string(kind.executable));
    }
    if (bundle_version != request.expected_version_name) {
        return fail(downloaded + " is not version " + request.expected_version_name);
    }

    const std::string executable_in_app = kind.ExecutableInApp();
    const Path executable = app / executable_in_app;
    NIGHTCAP_TRY(uuid, ReadMachOUuid(executable));
    if (request.expected_uuid && uuid != *request.expected_uuid) {
        return fail(downloaded + " build is not the catalog's build");
    }

    TreeDigest digest = builder.Finish();
    const std::string* executable_hash = digest.FindFile(executable_in_app);
    if (executable_hash == nullptr) return fail("the archive has no " + executable_in_app);
    if (request.expected_executable_sha256 && *executable_hash != *request.expected_executable_sha256) {
        return fail(downloaded + " build is not the catalog's build: its executable hash differs");
    }

    PayloadMetadata metadata;
    metadata.version_name = request.expected_version_name;
    metadata.client_version = request.client_version;
    metadata.macho_uuid = uuid;
    metadata.executable_sha256 = *executable_hash;
    metadata.tree_sha256 = digest.sha256_tree;
    metadata.file_count = digest.file_count;
    metadata.source = request.source;
    metadata.imported_at = UtcTimestamp(NowEpoch());
    metadata.compatibility_status = request.listed ? "exact-supported" : "verified-candidate";
    metadata.client = std::string(kind.channel);
    const std::string bytes = DumpJson(metadata.ToJson());
    metadata.file_sha256 = Sha256Hex(bytes);
    AtomicWriteOptions options;
    options.mode = 0444;
    options.temp_prefix = ".tmp-";
    NIGHTCAP_TRY_VOID(WriteFileAtomic(request.target_dir / kMetadataName, bytes, options));
    NIGHTCAP_TRY_VOID(Seal(request.target_dir));
    return metadata;
}

}  // namespace nightcap::update
