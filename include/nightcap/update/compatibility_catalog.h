// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_UPDATE_COMPATIBILITY_CATALOG_H_
#define NIGHTCAP_UPDATE_COMPATIBILITY_CATALOG_H_

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace nightcap::update {

struct SupportedPayloadProfile {
  std::string version_name;
  std::string client_version;
  // The executable's LC_UUID, 32 lowercase hex digits.
  std::string build_id;
};

// Orders Roblox version names such as 0.747.0.7471481 by their numbers:
// negative, zero or positive as left is older than, equal to or newer than
// right. A part that is not a number orders as 0.
int CompareVersionNames(std::string_view left, std::string_view right);

struct CompatibilityCatalogResult {
  std::vector<SupportedPayloadProfile> profiles;
  std::string error;

  explicit operator bool() const { return error.empty(); }
};

CompatibilityCatalogResult LoadCompatibilityCatalog(
    const std::filesystem::path& path);

std::optional<SupportedPayloadProfile> PreferredSupportedProfile(
    const std::vector<SupportedPayloadProfile>& profiles);

std::optional<SupportedPayloadProfile> FindSupportedProfile(
    const std::vector<SupportedPayloadProfile>& profiles,
    std::string_view version_name, std::string_view client_version = {});

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_COMPATIBILITY_CATALOG_H_
