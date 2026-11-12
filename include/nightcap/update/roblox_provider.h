// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_UPDATE_ROBLOX_PROVIDER_H_
#define NIGHTCAP_UPDATE_ROBLOX_PROVIDER_H_

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

#include "nightcap/update/client_provider.h"
#include "nightcap/update/http_download.h"

namespace nightcap::update {

// Reads `{"version":"0.747.0.7471481","clientVersionUpload":"version-…"}`.
ProviderVersion ParseRobloxClientVersion(std::string_view response);

// Empty for a malformed client version.
std::string RobloxClientArchiveUrl(std::string_view client_version);

// Roblox's deployment servers; neither request needs an account.
class RobloxProvider final : public ClientProvider {
 public:
  using MetadataFetcher = std::function<HttpBytesResult()>;
  using Downloader = std::function<HttpDownloadResult(
      const HttpTransferRequest&, const std::filesystem::path&, int)>;

  explicit RobloxProvider(MetadataFetcher metadata = {},
                          Downloader download = DownloadFile);
  std::string_view name() const override { return "roblox"; }

  ProviderVersion CheckLatest() const override;

  ProviderDownloadResult DownloadExact(
      const ProviderVersion& version,
      const std::filesystem::path& output_directory,
      int progress_fd = -1) const override;
  ProviderDownloadResult DownloadVerified(
      const ProviderVersion& version,
      const std::filesystem::path& output_directory, int progress_fd,
      const ArchiveValidator& validate) const override;

 private:
  MetadataFetcher metadata_;
  Downloader download_;
};

}  // namespace nightcap::update

#endif
