// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_UPDATE_CLIENT_PROVIDER_H_
#define NIGHTCAP_UPDATE_CLIENT_PROVIDER_H_

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/update/payload_integrity.h"

namespace nightcap::update {

// `client_version` is the `version-<hex>` name the download is filed under.
struct ProviderVersion {
  std::string version_name;
  std::string client_version;
  std::string error;

  explicit operator bool() const {
    return error.empty() && !version_name.empty() &&
           IsClientVersion(client_version);
  }
};

struct ProviderDownloadResult {
  std::vector<std::filesystem::path> archives;
  // Provider that produced the archives, so a stored payload can be traced
  // back to where it came from.
  std::string source;
  std::string error;

  explicit operator bool() const { return error.empty() && !archives.empty(); }
};

using ArchiveValidator =
    std::function<std::string(const ProviderDownloadResult&)>;

class ClientProvider {
 public:
  virtual ~ClientProvider() = default;

  virtual std::string_view name() const = 0;

  virtual ProviderVersion CheckLatest() const = 0;

  virtual ProviderDownloadResult DownloadExact(
      const ProviderVersion& version,
      const std::filesystem::path& output_directory, int progress_fd) const = 0;

  // `validate` returns an error for an archive that must not be used.
  virtual ProviderDownloadResult DownloadVerified(
      const ProviderVersion& version,
      const std::filesystem::path& output_directory, int progress_fd,
      const ArchiveValidator& validate) const;
};

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_CLIENT_PROVIDER_H_
