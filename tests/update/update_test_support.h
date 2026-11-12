// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_TESTS_UPDATE_UPDATE_TEST_SUPPORT_H_
#define NIGHTCAP_TESTS_UPDATE_UPDATE_TEST_SUPPORT_H_

#include <minizip/zip.h>
#include <stdlib.h>
#include <sys/stat.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "nightcap/update/payload_integrity.h"

namespace nightcap::update::test_support {

class TemporaryDirectory final {
 public:
  TemporaryDirectory() {
    char pattern[] = "/tmp/nightcap_update_XXXXXX";
    const char* created = mkdtemp(pattern);
    if (created != nullptr) root_ = created;
  }

  ~TemporaryDirectory() {
    std::error_code error;
    std::filesystem::remove_all(root_, error);
  }

  const std::filesystem::path& root() const { return root_; }

 private:
  std::filesystem::path root_;
};

inline void Write(const std::filesystem::path& path, std::string_view contents) {
  std::filesystem::create_directories(path.parent_path());
  std::ofstream(path, std::ios::binary) << contents;
  // Approval artifacts are rejected when group or world writable, which a
  // permissive umask would otherwise leave them.
  chmod(path.c_str(), 0600);
}

inline std::string ReadFile(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(input),
                     std::istreambuf_iterator<char>());
}

// One client build as the catalog, the payload metadata and the store name it.
struct ClientBuild {
  std::string version_name;
  std::string client_version;
  std::string uuid;

  std::string payload_id() const { return client_version + "-" + uuid; }
};

inline const ClientBuild kSupportedBuild{"0.727.0.7271199", "version-1686400865ae0e40",
                                         "1686400865ae0e408cd7bd67de7a4396"};
inline const ClientBuild kCandidateBuild{"0.732.0.7321043", "version-a6c1f5c57f9d7aa3",
                                         "a6c1f5c57f9d7aa3fb99a5fa30565e07"};

// A well-formed payload ID for a payload that need not exist.
inline std::string FakePayloadId(char digit) {
  return "version-" + std::string(16, digit) + "-" + std::string(32, digit);
}

inline std::string CatalogJson(const ClientBuild& build) {
  return nlohmann::json(
             {{"schema_version", 1},
              {"profiles", nlohmann::json::array({{{"version_name", build.version_name},
                                                   {"client_version", build.client_version},
                                                   {"macho_uuid", build.uuid},
                                                   {"status", "supported"},
                                                   {"default_allowed", true}}})}})
             .dump(2) +
         "\n";
}

inline nlohmann::json PayloadMetadataJson(const std::filesystem::path& prepared, const ClientBuild& build) {
  std::string error;
  std::size_t files = 0;
  const std::string tree = HashAssetTree(prepared / kPayloadAppDirectory, &files, &error);
  return {{"schema_version", 1},
          {"client", "MacPlayer"},
          {"version_name", build.version_name},
          {"client_version", build.client_version},
          {"macho_uuid", build.uuid},
          {"sha256", {{"executable", HashRegularFile(prepared / kPayloadExecutable)}}},
          {"app", {{"file_count", files}, {"sha256_tree", tree}}}};
}

inline const char kPayloadFixtureResource[] = "RobloxPlayer.app/Contents/Resources/content/fixture";

inline nlohmann::json WritePreparedPayload(const std::filesystem::path& prepared, const ClientBuild& build,
                                           std::string_view executable = "mach-o executable") {
  Write(prepared / kPayloadExecutable, executable);
  Write(prepared / kPayloadAppDirectory / "Contents/Info.plist", "<plist/>");
  Write(prepared / kPayloadFixtureResource, "resource");
  const nlohmann::json metadata = PayloadMetadataJson(prepared, build);
  Write(prepared / kPayloadMetadataFile, metadata.dump(2) + "\n");
  return metadata;
}

// What nightcap-run prints for a test launch that passes.
inline const char kPassingLaunchLog[] =
    "[nightcap] patch 'inert crash reporter' applied\n"
    "[nightcap] patch 'no client self-update' applied\n"
    "  [window] first Roblox frame presented\n"
    "  [window] SwapBuffers #240 window=0x1234\n"
    "  [window] automatic exit requested 5000 ms after first present\n";

using ZipEntries = std::vector<std::pair<std::string, std::string>>;

inline bool WriteZip(const std::filesystem::path& path, const ZipEntries& entries) {
  zipFile archive = zipOpen64(path.c_str(), APPEND_STATUS_CREATE);
  if (archive == nullptr) return false;
  for (const auto& [name, contents] : entries) {
    if (zipOpenNewFileInZip64(archive, name.c_str(), nullptr, nullptr, 0, nullptr, 0, nullptr, Z_DEFLATED,
                              Z_DEFAULT_COMPRESSION, 1) != ZIP_OK ||
        zipWriteInFileInZip(archive, contents.data(), static_cast<unsigned int>(contents.size())) != ZIP_OK ||
        zipCloseFileInZip(archive) != ZIP_OK) {
      zipClose(archive, nullptr);
      return false;
    }
  }
  return zipClose(archive, nullptr) == ZIP_OK;
}

// Roblox's Mac client zip in miniature.
inline ZipEntries ClientArchiveEntries(std::string_view version_name, std::string executable) {
  return {
      {"RobloxPlayer.app/Contents/Info.plist",
       "<plist version=\"1.0\"><dict>\n\t<key>CFBundleExecutable</key>\n\t<string>RobloxPlayer</string>\n"
       "\t<key>CFBundleShortVersionString</key>\n\t<string>" +
           std::string(version_name) + "</string>\n</dict></plist>\n"},
      {"RobloxPlayer.app/Contents/MacOS/RobloxPlayer", std::move(executable)},
      {"RobloxPlayer.app/Contents/Resources/content/fonts/font.ttf", "font"},
  };
}

}  // namespace nightcap::update::test_support

#endif
