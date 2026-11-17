// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPDATE_ROBLOX_CATALOG_H_
#define NIGHTCAP_UPDATE_ROBLOX_CATALOG_H_

#include <string>
#include <vector>

#include "update/io/util.h"

namespace nightcap::update {

constexpr std::uint64_t kCatalogLimit = 4 * kMiB;

struct CatalogProfile {
  std::string version_name;
  std::string client_version;
  std::string macho_uuid;
};

struct Catalog {
  std::vector<CatalogProfile> profiles;
  std::string file_sha256;

  const CatalogProfile* Preferred() const;
  const CatalogProfile* Find(std::string_view version_name, std::string_view client_version) const;
  const CatalogProfile* FindClient(std::string_view client_version) const;
};

Result<Catalog> LoadCatalog(const Path& file);

int CompareVersionNames(std::string_view a, std::string_view b);
bool IsClientVersion(std::string_view text);
bool IsRobloxPayloadId(std::string_view text);

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_ROBLOX_CATALOG_H_
