// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/update/roblox_provider.h"

#define JSON_NOEXCEPTION 1
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <string>
#include <utility>
#include <vector>

namespace nightcap::update {
namespace {

constexpr std::size_t kMaximumMetadataBytes = 64U * 1024U;
constexpr std::size_t kMaximumArchiveBytes = 1024ULL * 1024ULL * 1024ULL;
constexpr std::string_view kVersionUrl =
    "https://clientsettingscdn.roblox.com/v2/client-version/MacPlayer";
constexpr std::string_view kArchiveUrlPrefix = "https://setup.rbxcdn.com/mac/";

const std::vector<std::string> kMetadataHosts = {"clientsettingscdn.roblox.com"};
const std::vector<std::string> kDownloadHosts = {"setup.rbxcdn.com"};

HttpBytesResult FetchMetadata() {
  HttpTransferRequest request;
  request.url = std::string(kVersionUrl);
  request.allowed_hosts = kMetadataHosts;
  request.maximum_bytes = kMaximumMetadataBytes;
  request.connect_timeout_ms = 5000;
  request.transfer_timeout_ms = 15000;
  request.maximum_attempts = 2;
  return DownloadBytes(request);
}

// Dotted numbers, as in 0.747.0.7471481.
bool IsVersionName(std::string_view value) {
  return !value.empty() && value.size() <= 64 && value.front() != '.' &&
         value.back() != '.' && value.find("..") == value.npos &&
         std::all_of(value.begin(), value.end(), [](char character) {
           return character == '.' || (character >= '0' && character <= '9');
         });
}

bool ZipMagic(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  char magic[4] = {};
  input.read(magic, sizeof(magic));
  return input.gcount() == 4 && magic[0] == 'P' && magic[1] == 'K' &&
         (magic[2] == 3 || magic[2] == 5 || magic[2] == 7) &&
         (magic[3] == 4 || magic[3] == 6 || magic[3] == 8);
}

}  // namespace

ProviderDownloadResult ClientProvider::DownloadVerified(
    const ProviderVersion& version, const std::filesystem::path& directory,
    int progress_fd, const ArchiveValidator& validate) const {
  auto result = DownloadExact(version, directory, progress_fd);
  if (result && validate) result.error = validate(result);
  if (!result && result.error.empty())
    result.error = "provider returned no client archive";
  return result;
}

ProviderVersion ParseRobloxClientVersion(std::string_view response) {
  ProviderVersion result;
  const nlohmann::json document =
      nlohmann::json::parse(response, nullptr, false);
  if (document.is_object() && document.contains("version") &&
      document["version"].is_string() &&
      document.contains("clientVersionUpload") &&
      document["clientVersionUpload"].is_string()) {
    result.version_name = document["version"].get<std::string>();
    result.client_version = document["clientVersionUpload"].get<std::string>();
  }
  if (!result || !IsVersionName(result.version_name)) {
    result = {};
    result.error = "Roblox returned no usable client version";
  }
  return result;
}

std::string RobloxClientArchiveUrl(std::string_view client_version) {
  if (!IsClientVersion(client_version)) return {};
  return std::string(kArchiveUrlPrefix) + std::string(client_version) +
         "-RobloxPlayer.zip";
}

RobloxProvider::RobloxProvider(MetadataFetcher metadata, Downloader download)
    : metadata_(std::move(metadata)), download_(std::move(download)) {
  if (!metadata_) metadata_ = FetchMetadata;
}

ProviderVersion RobloxProvider::CheckLatest() const {
  const HttpBytesResult metadata = metadata_();
  if (!metadata) return ProviderVersion{{}, {}, metadata.error};
  return ParseRobloxClientVersion(metadata.bytes);
}

ProviderDownloadResult RobloxProvider::DownloadExact(
    const ProviderVersion& version,
    const std::filesystem::path& output_directory, int progress_fd) const {
  return DownloadVerified(version, output_directory, progress_fd, {});
}

ProviderDownloadResult RobloxProvider::DownloadVerified(
    const ProviderVersion& version,
    const std::filesystem::path& output_directory, int progress_fd,
    const ArchiveValidator& validate) const {
  ProviderDownloadResult result;
  result.source = std::string(name());
  const std::string url = RobloxClientArchiveUrl(version.client_version);
  if (!version || url.empty()) {
    result.error = "invalid Roblox client version";
    return result;
  }
  std::error_code filesystem_error;
  std::filesystem::create_directories(output_directory, filesystem_error);
  if (filesystem_error ||
      std::filesystem::is_symlink(output_directory, filesystem_error)) {
    result.error = "cannot create Roblox download directory";
    return result;
  }
  const std::filesystem::path destination =
      output_directory / (version.client_version + "-RobloxPlayer.zip");
  HttpTransferRequest request;
  request.url = url;
  request.allowed_hosts = kDownloadHosts;
  request.maximum_bytes = kMaximumArchiveBytes;
  // 150 MiB over a slow link is not a failed transfer; stalls are caught by
  // the low-speed guard instead.
  request.transfer_timeout_ms = 0;
  // A rejected archive explains the failure better than a later transfer error.
  std::string rejection;
  const auto accept = [&]() {
    result.archives = {destination};
    result.error.clear();
    if (validate) result.error = validate(result);
    if (result) return true;
    rejection = result.error;
    result.archives.clear();
    std::filesystem::remove(destination, filesystem_error);
    return false;
  };
  // An archive left by an interrupted update is used when it still verifies.
  if (ZipMagic(destination) && accept()) return result;
  const auto downloaded = download_(request, destination, progress_fd);
  if (!downloaded || !ZipMagic(destination)) {
    std::filesystem::remove(destination, filesystem_error);
    result.error = downloaded ? "Roblox response is not a ZIP archive"
                              : downloaded.error;
    return result;
  }
  if (accept()) return result;
  if (!rejection.empty()) result.error = rejection;
  if (result.error.empty()) result.error = "Roblox returned no usable client";
  return result;
}

}  // namespace nightcap::update
