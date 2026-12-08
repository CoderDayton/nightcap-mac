// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_TESTS_UPDATE_TEST_SUPPORT_H_
#define NIGHTCAP_TESTS_UPDATE_TEST_SUPPORT_H_

#include <fcntl.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include <minizip/zip.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "nightcap/macho/image.h"
#include "update/io/atomic_file.h"
#include "update/roblox/approval.h"
#include "update/roblox/catalog.h"
#include "update/roblox/payload.h"
#include "update/core/store.h"
#include "update/io/tree_hash.h"
#include "update/io/util.h"

namespace nightcap::update::testing {

class TempDir {
public:
    TempDir() {
        const char* base = std::getenv("TMPDIR");
        std::string pattern = std::string(base != nullptr && *base != '\0' ? base : "/tmp") + "/nightcap-update-XXXXXX";
        if (mkdtemp(pattern.data()) != nullptr) path_ = pattern;
    }
    ~TempDir() {
        if (!path_.empty()) (void)RemoveTreeWritable(path_);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    const Path& path() const { return path_; }
    Path operator/(const std::string& name) const { return path_ / name; }

private:
    Path path_;
};

inline void WriteText(const Path& path, const std::string& content, mode_t mode = 0644) {
    std::filesystem::create_directories(path.parent_path());
    (void)chmod(path.c_str(), 0600);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << content;
    out.close();
    (void)chmod(path.c_str(), mode);
}

inline std::string ReadText(const Path& path) {
    std::ifstream in(path, std::ios::binary);
    std::stringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

struct ZipItem {
    std::string name;
    std::string content;
    bool symlink = false;
    bool stored = false;
};

inline void WriteZip(const Path& archive, const std::vector<ZipItem>& items) {
    std::filesystem::create_directories(archive.parent_path());
    zipFile zip = zipOpen64(archive.c_str(), 0);
    for (const ZipItem& item : items) {
        zip_fileinfo info{};
        info.external_fa = item.symlink ? (0120777U << 16) : (0100644U << 16);
        zipOpenNewFileInZip64(zip, item.name.c_str(), &info, nullptr, 0, nullptr, 0, nullptr,
                              item.stored ? 0 : Z_DEFLATED, Z_DEFAULT_COMPRESSION, 1);
        zipWriteInFileInZip(zip, item.content.data(), static_cast<unsigned>(item.content.size()));
        zipCloseFileInZip(zip);
    }
    zipClose(zip, nullptr);
}

inline std::optional<std::string> FixtureExecutable() {
#ifdef NIGHTCAP_MACHO_FIXTURE_DIR
    const Path path = Path(NIGHTCAP_MACHO_FIXTURE_DIR) / "fixture";
    if (!std::filesystem::exists(path)) return std::nullopt;
    return ReadText(path);
#else
    return std::nullopt;
#endif
}

inline std::string FixtureUuid(const std::string& bytes) {
    const auto* data = reinterpret_cast<const std::byte*>(bytes.data());
    auto slice = macho::select_slice({data, bytes.size()}, macho::CpuType::kX86_64);
    auto image = macho::parse_image(*slice);
    static constexpr char kHex[] = "0123456789abcdef";
    std::string uuid;
    for (const std::uint8_t byte : *image->uuid) {
        uuid.push_back(kHex[byte >> 4]);
        uuid.push_back(kHex[byte & 0x0F]);
    }
    return uuid;
}

inline std::string InfoPlist(const std::string& version, const std::string& executable = "RobloxPlayer") {
    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>\n"
           "<key>CFBundleExecutable</key>\n<string>" +
           executable +
           "</string>\n"
           "<key>CFBundleShortVersionString</key><string>" +
           version + "</string>\n</dict></plist>\n";
}

inline std::vector<ZipItem> ClientItems(const std::string& version, const std::string& executable,
                                        const std::string& top = "RobloxPlayer.app") {
    return {
        {top + "/Contents/", "", false, false},
        {top + "/Contents/Info.plist", InfoPlist(version), false, false},
        {top + "/Contents/MacOS/RobloxPlayer", executable, false, false},
        {top + "/Contents/Resources/", "", false, false},
        {top + "/Contents/Resources/content.txt", "hello roblox\n", false, false}};
}

inline std::string HexOf(char digit, std::size_t length) { return std::string(length, digit); }

inline std::string ClientVersion(char digit) { return "version-" + HexOf(digit, 16); }

struct BuiltPayload {
    PayloadMetadata metadata;
    Path directory;
};

inline BuiltPayload BuildPayload(const Path& store_root, const std::string& version_name, char client_digit,
                                 const std::string& uuid, const std::string& executable_content = "binary") {
    BuiltPayload built;
    built.metadata.version_name = version_name;
    built.metadata.client_version = ClientVersion(client_digit);
    built.metadata.macho_uuid = uuid;
    built.directory = store_root / "payloads" / built.metadata.payload_id();
    const Path app = built.directory / "RobloxPlayer.app";
    WriteText(app / "Contents" / "Info.plist", InfoPlist(version_name));
    WriteText(app / "Contents" / "MacOS" / "RobloxPlayer", executable_content);
    std::filesystem::create_directories(app / "Contents" / "Resources");
    WriteText(app / "Contents" / "Resources" / "data.bin", "resource-" + version_name);
    auto digest = HashTree(app);
    built.metadata.executable_sha256 = *digest->FindFile("Contents/MacOS/RobloxPlayer");
    built.metadata.tree_sha256 = digest->sha256_tree;
    built.metadata.file_count = digest->file_count;
    built.metadata.source = "roblox";
    built.metadata.imported_at = "2026-01-01T00:00:00Z";
    built.metadata.compatibility_status = "verified-candidate";
    const std::string bytes = DumpJson(built.metadata.ToJson());
    built.metadata.file_sha256 = Sha256Hex(bytes);
    WriteText(built.directory / "roblox_payload.json", bytes, 0444);
    std::error_code error;
    for (std::filesystem::recursive_directory_iterator it(built.directory, error), end; it != end;
         it.increment(error)) {
        if (it->is_regular_file()) chmod(it->path().c_str(), 0444);
    }
    std::vector<Path> directories;
    for (std::filesystem::recursive_directory_iterator it(built.directory, error), end; it != end;
         it.increment(error)) {
        if (it->is_directory()) directories.push_back(it->path());
    }
    for (auto it = directories.rbegin(); it != directories.rend(); ++it) chmod(it->c_str(), 0555);
    chmod(built.directory.c_str(), 0555);
    return built;
}

inline nlohmann::json ManifestFor(const PayloadMetadata& metadata, const std::string& approval_path = "",
                                  std::int64_t epoch = 1000) {
    nlohmann::json manifest = {
        {"schema_version", 1},
        {"payload_id", metadata.payload_id()},
        {"payload_path", "payloads/" + metadata.payload_id()},
        {"version_name", metadata.version_name},
        {"client_version", metadata.client_version},
        {"macho_uuid", metadata.macho_uuid},
        {"payload_sha256", metadata.executable_sha256},
        {"activated_at_epoch", epoch},
    };
    if (!approval_path.empty()) manifest["approval_path"] = approval_path;
    return manifest;
}

inline void WriteCatalog(const Path& file,
                         const std::vector<std::tuple<std::string, std::string, std::string, std::string>>& rows) {
    nlohmann::json profiles = nlohmann::json::array();
    for (const auto& [version, client, uuid, executable_sha256] : rows) {
        profiles.push_back(
            {{"version_name", version},
             {"client_version", client},
             {"macho_uuid", uuid},
             {"executable_sha256", executable_sha256},
             {"status", "supported"},
             {"default_allowed", true},
             {"reason", "test"}});
    }
    WriteText(file, DumpJson({{"schema_version", 1}, {"profiles", profiles}}));
}

}  // namespace nightcap::update::testing

#endif  // NIGHTCAP_TESTS_UPDATE_TEST_SUPPORT_H_
