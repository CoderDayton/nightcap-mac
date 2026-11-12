// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_UPDATE_PAYLOAD_INTEGRITY_H_
#define NIGHTCAP_UPDATE_PAYLOAD_INTEGRITY_H_

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

struct evp_md_ctx_st;

namespace nightcap::update {

class FileDigest final {
 public:
  FileDigest();
  ~FileDigest();
  FileDigest(const FileDigest&) = delete;
  FileDigest& operator=(const FileDigest&) = delete;

  bool valid() const noexcept { return context_ != nullptr; }
  bool Update(const void* data, std::size_t size);
  bool Update(std::string_view bytes);
  std::string FinalHex(std::size_t max_chars = 0);

 private:
  struct evp_md_ctx_st* context_ = nullptr;
};

std::string HashText(std::string_view text, std::string* error = nullptr);
std::string HashText(std::string_view text, std::size_t max_hex_chars,
                     std::string* error = nullptr);

// A prepared payload: Roblox's Mac zip unpacked, plus roblox_payload.json.
inline constexpr char kPayloadAppDirectory[] = "RobloxPlayer.app";
inline constexpr char kPayloadExecutable[] =
    "RobloxPlayer.app/Contents/MacOS/RobloxPlayer";
inline constexpr char kPayloadMetadataFile[] = "roblox_payload.json";

struct PayloadMetadata {
  // Roblox's version, such as 0.747.0.7471481.
  std::string version_name;
  // Roblox's name for the upload, such as version-8001f8762ae44efe.
  std::string client_version;
  // The executable's LC_UUID, 32 lowercase hex digits.
  std::string build_id;
  std::string executable_sha256;
  std::size_t app_file_count = 0;
  std::string app_tree_sha256;
};

// version- and 16 lowercase hex digits.
bool IsClientVersion(std::string_view value);

struct PayloadIntegrityResult {
  PayloadMetadata metadata;
  std::string payload_id;
  std::string error;

  explicit operator bool() const { return error.empty(); }
};

std::string HashRegularFile(const std::filesystem::path& path,
                            std::string* error = nullptr);

std::string HashAssetTree(const std::filesystem::path& root,
                          std::size_t* file_count,
                          std::string* error = nullptr);

// With `digest_record_directory`, the executable's digest is remembered there
// by file identity and reused until the file changes. The app tree is always
// hashed.
PayloadIntegrityResult VerifyPreparedPayload(
    const std::filesystem::path& directory,
    const std::filesystem::path& digest_record_directory = {});

// Reads and validates the immutable payload layout and metadata without
// rehashing the executable and the app tree. Callers that stage or
// promote new bytes must use VerifyPreparedPayload instead.
PayloadIntegrityResult InspectPreparedPayload(
    const std::filesystem::path& directory);

}

#endif
