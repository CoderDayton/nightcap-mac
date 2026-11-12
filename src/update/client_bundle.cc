// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/update/client_bundle.h"

#define JSON_NOEXCEPTION 1
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <span>
#include <string>

#include "nightcap/macho/image.h"
#include "nightcap/update/payload_integrity.h"
#include "nightcap/update/zip_archive.h"

namespace nightcap::update {
namespace {

constexpr std::size_t kMaximumPlistBytes = 1024U * 1024U;
// The 0.746 bundle unpacks to 288 MiB.
constexpr std::size_t kMaximumAppBytes = 2ULL * 1024ULL * 1024ULL * 1024ULL;
constexpr std::string_view kArchivePrefix = "RobloxPlayer.app/";

std::string ReadRegular(const std::filesystem::path& path, std::size_t maximum,
                        std::string* error) {
  const int descriptor = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
  if (descriptor < 0) {
    *error = "cannot open regular file: " + path.string();
    return {};
  }
  struct stat metadata = {};
  if (fstat(descriptor, &metadata) != 0 || !S_ISREG(metadata.st_mode) ||
      metadata.st_size < 0 ||
      static_cast<std::uintmax_t>(metadata.st_size) > maximum) {
    close(descriptor);
    *error = "file exceeds its size limit: " + path.string();
    return {};
  }
  std::string contents;
  contents.reserve(static_cast<std::size_t>(metadata.st_size));
  std::array<char, 64U * 1024U> buffer{};
  while (true) {
    const ssize_t bytes = read(descriptor, buffer.data(), buffer.size());
    if (bytes == 0) break;
    if (bytes < 0) {
      if (errno == EINTR) continue;
      close(descriptor);
      *error = "cannot read regular file: " + path.string();
      return {};
    }
    contents.append(buffer.data(), static_cast<std::size_t>(bytes));
  }
  close(descriptor);
  return contents;
}

bool WritePrivateFile(const std::filesystem::path& path,
                      std::string_view contents, std::string* error) {
  const int descriptor = open(
      path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
  if (descriptor < 0) {
    *error = "cannot create payload metadata";
    return false;
  }
  std::size_t offset = 0;
  while (offset < contents.size()) {
    const ssize_t bytes =
        write(descriptor, contents.data() + offset, contents.size() - offset);
    if (bytes < 0) {
      if (errno == EINTR) continue;
      close(descriptor);
      *error = "cannot write payload metadata";
      return false;
    }
    offset += static_cast<std::size_t>(bytes);
  }
  const bool synced = fsync(descriptor) == 0;
  close(descriptor);
  if (!synced) *error = "cannot persist payload metadata";
  return synced;
}

std::string UtcTimestamp() {
  const std::time_t now = std::time(nullptr);
  std::tm utc{};
  if (gmtime_r(&now, &utc) == nullptr) return "1970-01-01T00:00:00Z";
  std::array<char, 32> value{};
  std::strftime(value.data(), value.size(), "%Y-%m-%dT%H:%M:%SZ", &utc);
  return value.data();
}

// The string that follows `key` in an XML property list.
std::string PlistString(std::string_view plist, std::string_view key) {
  const std::string element = "<key>" + std::string(key) + "</key>";
  const std::size_t found = plist.find(element);
  if (found == plist.npos) return {};
  constexpr std::string_view kOpen = "<string>";
  const std::size_t open_tag = plist.find_first_not_of(
      " \t\r\n", found + element.size());
  if (open_tag == plist.npos || plist.substr(open_tag, kOpen.size()) != kOpen)
    return {};
  const std::size_t begin = open_tag + kOpen.size();
  const std::size_t end = plist.find("</string>", begin);
  if (end == plist.npos) return {};
  return std::string(plist.substr(begin, end - begin));
}

// The linker stamps each build with its own LC_UUID.
bool ReadMachOUuid(const std::filesystem::path& path, std::string* uuid,
                   std::string* error) {
  const int descriptor = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
  struct stat metadata = {};
  if (descriptor < 0 || fstat(descriptor, &metadata) != 0 ||
      !S_ISREG(metadata.st_mode) || metadata.st_size <= 0) {
    if (descriptor >= 0) close(descriptor);
    *error = "cannot open the Roblox executable";
    return false;
  }
  const auto size = static_cast<std::size_t>(metadata.st_size);
  void* mapping = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, descriptor, 0);
  close(descriptor);
  if (mapping == MAP_FAILED) {
    *error = "cannot map the Roblox executable";
    return false;
  }
  const std::span<const std::byte> bytes(static_cast<const std::byte*>(mapping),
                                         size);
  const auto slice = macho::select_slice(bytes, macho::CpuType::kX86_64);
  if (!slice) {
    *error = "Roblox executable is not x86_64: " + slice.error().message;
  } else if (const auto image = macho::parse_image(*slice); !image) {
    *error = "Roblox executable is not a usable Mach-O: " +
             image.error().message;
  } else if (image->file_type != macho::FileType::kExecute ||
             !image->entry_point.has_value() || !image->uuid.has_value()) {
    *error = "Roblox executable has no entry point or LC_UUID";
  } else {
    constexpr char kHex[] = "0123456789abcdef";
    uuid->clear();
    for (const std::uint8_t byte : *image->uuid) {
      uuid->push_back(kHex[byte >> 4]);
      uuid->push_back(kHex[byte & 0x0f]);
    }
  }
  munmap(mapping, size);
  return error->empty();
}

}  // namespace

PreparedPayload PreparePayloadFromArchive(
    const std::filesystem::path& archive,
    const ExpectedPayloadIdentity& expected,
    const std::filesystem::path& workspace, std::string_view source) {
  PreparedPayload result;
  if (expected.version_name.empty() ||
      !IsClientVersion(expected.client_version)) {
    result.error = "expected Roblox client identity is invalid";
    return result;
  }
  std::error_code filesystem_error;
  std::filesystem::create_directories(workspace, filesystem_error);
  if (filesystem_error ||
      !std::filesystem::is_empty(workspace, filesystem_error)) {
    result.error = "payload preparation workspace must be empty";
    return result;
  }
  const ZipListResult listed = ListZipEntries(archive);
  if (!listed) {
    result.error = listed.error;
    return result;
  }
  for (const ZipEntry& entry : listed.entries) {
    // The app tree is hashed file by file; a link would hash its target's
    // bytes under a second name or point outside the payload.
    if (entry.symbolic_link) {
      result.error = "Roblox archive contains a symbolic link: " + entry.name;
      return result;
    }
    if (entry.name.substr(0, kArchivePrefix.size()) != kArchivePrefix) {
      result.error = "Roblox archive has an entry outside RobloxPlayer.app: " +
                     entry.name;
      return result;
    }
  }
  const std::filesystem::path prepared = workspace / "prepared";
  std::filesystem::create_directories(prepared, filesystem_error);
  std::size_t file_count = 0;
  if (filesystem_error ||
      !ExtractZipPrefix(archive, kArchivePrefix,
                        prepared / kPayloadAppDirectory, kMaximumAppBytes,
                        &file_count, &result.error) ||
      file_count == 0) {
    if (result.error.empty()) result.error = "Roblox archive contains no app";
    return result;
  }
  const std::string plist = ReadRegular(
      prepared / kPayloadAppDirectory / "Contents/Info.plist",
      kMaximumPlistBytes, &result.error);
  if (!result.error.empty()) return result;
  if (PlistString(plist, "CFBundleExecutable") != "RobloxPlayer" ||
      PlistString(plist, "CFBundleShortVersionString") !=
          expected.version_name) {
    result.error = "downloaded Roblox is not version " + expected.version_name;
    return result;
  }
  std::string build_id;
  if (!ReadMachOUuid(prepared / kPayloadExecutable, &build_id, &result.error)) {
    return result;
  }
  if (expected.exact_build_id.has_value() &&
      build_id != *expected.exact_build_id) {
    result.error = "downloaded Roblox build is not the catalog's build";
    return result;
  }
  std::string hash_error;
  std::size_t file_count_verified = 0;
  const std::string tree_hash = HashAssetTree(
      prepared / kPayloadAppDirectory, &file_count_verified, &hash_error);
  const std::string executable_hash =
      hash_error.empty()
          ? HashRegularFile(prepared / kPayloadExecutable, &hash_error)
          : std::string();
  if (!hash_error.empty()) {
    result.error = hash_error;
    return result;
  }
  const nlohmann::json metadata = {
      {"schema_version", 1},
      {"client", "MacPlayer"},
      {"version_name", expected.version_name},
      {"client_version", expected.client_version},
      {"macho_uuid", build_id},
      {"sha256", {{"executable", executable_hash}}},
      {"app",
       {{"file_count", file_count_verified}, {"sha256_tree", tree_hash}}},
      {"source", std::string(source)},
      {"imported_at", UtcTimestamp()},
      {"compatibility_status", expected.exact_build_id.has_value()
                                   ? "exact-supported"
                                   : "verified-candidate"},
  };
  if (!WritePrivateFile(prepared / kPayloadMetadataFile,
                        metadata.dump(2) + "\n", &result.error)) {
    return result;
  }
  // The hashes above came from these bytes; PayloadStore::Stage hashes the
  // copy that reaches the store, so only shape and identity are checked here.
  const std::string payload_id = expected.client_version + "-" + build_id;
  const PayloadIntegrityResult verified = InspectPreparedPayload(prepared);
  if (!verified || verified.payload_id != payload_id) {
    result.error =
        verified ? "prepared payload identity changed" : verified.error;
    return result;
  }
  result.directory = prepared;
  result.payload_id = payload_id;
  result.version_name = expected.version_name;
  result.client_version = expected.client_version;
  result.build_id = build_id;
  return result;
}

ExpectedPayloadIdentity ExactPayloadIdentity(
    const SupportedPayloadProfile& profile) {
  return {profile.version_name, profile.client_version, profile.build_id};
}

}  // namespace nightcap::update
