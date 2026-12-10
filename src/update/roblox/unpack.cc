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
#include <cctype>
#include <span>

#include "nightcap/macho/image.h"
#include "nightcap/runtime/text_file.h"
#include "update/io/atomic_file.h"
#include "update/io/tree_hash.h"
#include "update/io/zip_reader.h"

namespace nightcap::update {
namespace {

constexpr std::string_view kAppPrefix = "RobloxPlayer.app/";
constexpr std::string_view kControllerInteractionKey = "<key>GCSupportsControllerUserInteraction</key>";

Result<std::string> EnableControllerInteraction(std::string plist) {
    const std::size_t plist_tag = plist.find("<plist");
    if (plist_tag == std::string::npos) return fail("Info.plist is not an XML property list");
    const std::size_t root_dict = plist.find("<dict>", plist_tag);
    if (root_dict == std::string::npos) return fail("Info.plist has no root dictionary");

    const std::size_t key = plist.find(kControllerInteractionKey, root_dict);
    if (key == std::string::npos) {
        plist.insert(root_dict + std::string_view("<dict>").size(),
                     "\n\t<key>GCSupportsControllerUserInteraction</key>\n\t<true/>");
        return plist;
    }
    if (plist.find(kControllerInteractionKey, key + kControllerInteractionKey.size()) != std::string::npos) {
        return fail("Info.plist contains duplicate GCSupportsControllerUserInteraction keys");
    }

    std::size_t value = key + kControllerInteractionKey.size();
    while (value < plist.size() && std::isspace(static_cast<unsigned char>(plist[value])) != 0) ++value;
    const std::string_view remainder(plist.data() + value, plist.size() - value);
    const auto boolean_size = [](std::string_view text, std::string_view name) -> std::size_t {
        if (!text.starts_with(name)) return 0;
        std::size_t end = name.size();
        while (end < text.size() && std::isspace(static_cast<unsigned char>(text[end])) != 0) ++end;
        if (end + 1 >= text.size() || text[end] != '/' || text[end + 1] != '>') return 0;
        return end + 2;
    };
    if (boolean_size(remainder, "<true") != 0) return plist;
    const std::size_t false_size = boolean_size(remainder, "<false");
    if (false_size != 0) {
        plist.replace(value, false_size, "<true/>");
        return plist;
    }
    return fail("Info.plist GCSupportsControllerUserInteraction is not a Boolean");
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
    const Path app = request.target_dir / "RobloxPlayer.app";
    NIGHTCAP_TRY_VOID(MakeDirectories(app, 0755));
    std::size_t index = 0;
    return ForEachZipEntry(
        request.archive, kMaximumArchiveEntries, [](const ZipEntry& entry) { return !entry.directory; },
        [&](const ZipEntry& entry, ZipStream* stream) -> Result<void> {
            const std::string relative = entry.name.substr(std::min(entry.name.size(), kAppPrefix.size()));
            if (entry.directory) {
                return MakeDirectories(app / relative, 0755);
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
            if (relative == "Contents/Info.plist") {
                if (entry.uncompressed_size > kPayloadMetadataLimit) {
                    return fail("downloaded Roblox: Info.plist exceeds the metadata size limit");
                }
                std::string contents;
                contents.reserve(static_cast<std::size_t>(entry.uncompressed_size));
                std::array<char, 65536> buffer{};
                while (true) {
                    NIGHTCAP_TRY(count, stream->Read(buffer.data(), buffer.size()));
                    if (count == 0) break;
                    if (contents.size() + count > kPayloadMetadataLimit) {
                        return fail("downloaded Roblox: Info.plist exceeds the metadata size limit");
                    }
                    contents.append(buffer.data(), count);
                }
                if (contents.size() != entry.uncompressed_size) {
                    return fail("downloaded Roblox: Info.plist has an unexpected length");
                }
                NIGHTCAP_TRY(updated, EnableControllerInteraction(std::move(contents)));
                hash.Update(updated);
                if (!runtime::WriteAll(fd, updated)) {
                    return fail("cannot write " + destination.string() + ": " + StrError(errno));
                }
            } else {
                std::array<char, 65536> buffer{};
                while (true) {
                    NIGHTCAP_TRY(count, stream->Read(buffer.data(), buffer.size()));
                    if (count == 0) break;
                    hash.Update(buffer.data(), count);
                    if (!runtime::WriteAll(fd, std::string_view(buffer.data(), count))) {
                        return fail("cannot write " + destination.string() + ": " + StrError(errno));
                    }
                }
            }
            if (fsync(fd) != 0) return fail("cannot sync " + destination.string() + ": " + StrError(errno));
            builder->Add(relative, hash.FinishHex());
            return {};
        });
}

Result<void> Seal(const Path& root) {
    std::vector<Path> directories;
    std::error_code error;
    for (std::filesystem::recursive_directory_iterator it(root, error), end; !error && it != end; it.increment(error)) {
        if (it->is_directory(error)) {
            directories.push_back(it->path());
        } else if (it->is_regular_file(error) && chmod(it->path().c_str(), 0444) != 0) {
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
    NIGHTCAP_TRY(entries, ListZipEntries(request.archive, kMaximumArchiveEntries));
    std::uint64_t total = 0;
    for (const ZipEntry& entry : entries) {
        if (entry.name.rfind(kAppPrefix, 0) != 0 && entry.name + "/" != kAppPrefix) {
            return fail("the archive entry " + entry.name + " is outside RobloxPlayer.app");
        }
        total += entry.uncompressed_size;
        if (total > kMaximumUnpackedBytes) return fail("the archive unpacks to more than 2 GiB");
    }
    NIGHTCAP_TRY_VOID(RequireFreeSpace(request.target_dir, total + 64 * kMiB));

    TreeHashBuilder builder;
    NIGHTCAP_TRY_VOID(ExtractAll(request, &builder));
    const Path app = request.target_dir / "RobloxPlayer.app";

    NIGHTCAP_TRY_IN(plist, ReadFileBounded(app / "Contents" / "Info.plist", kPayloadMetadataLimit),
                    std::string("downloaded Roblox"));
    if (plist.find("<plist") == std::string::npos) return fail("downloaded Roblox: Info.plist is not an XML plist");
    NIGHTCAP_TRY(bundle_executable, PlistString(plist, "CFBundleExecutable"));
    NIGHTCAP_TRY(bundle_version, PlistString(plist, "CFBundleShortVersionString"));
    if (bundle_executable != "RobloxPlayer") return fail("downloaded Roblox does not run RobloxPlayer");
    if (bundle_version != request.expected_version_name) {
        return fail("downloaded Roblox is not version " + request.expected_version_name);
    }

    const Path executable = app / kExecutableInApp;
    NIGHTCAP_TRY(uuid, ReadMachOUuid(executable));
    if (request.expected_uuid && uuid != *request.expected_uuid) {
        return fail("downloaded Roblox build is not the catalog's build");
    }

    TreeDigest digest = builder.Finish();
    const std::string* executable_hash = digest.FindFile(kExecutableInApp);
    if (executable_hash == nullptr) return fail("the archive has no " + std::string(kExecutableInApp));
    if (request.expected_executable_sha256 && *executable_hash != *request.expected_executable_sha256) {
        return fail("downloaded Roblox build is not the catalog's build: its executable hash differs");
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
