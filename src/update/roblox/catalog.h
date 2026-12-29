// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPDATE_ROBLOX_CATALOG_H_
#define NIGHTCAP_UPDATE_ROBLOX_CATALOG_H_

#include <string>
#include <string_view>
#include <vector>

#include "update/io/util.h"

namespace nightcap::update {

constexpr std::uint64_t kCatalogLimit = 4 * kMiB;

struct CatalogProfile {
    std::string version_name;
    std::string client_version;
    std::string macho_uuid;
    std::string executable_sha256;
};

// How many Roblox versions an installed client may trail the newest one and still join games.
constexpr int kDefaultRequiredAfter = 1;

struct Catalog {
    std::vector<CatalogProfile> profiles;
    int required_after = kDefaultRequiredAfter;

    const CatalogProfile* Find(std::string_view version_name, std::string_view client_version) const;
    const CatalogProfile* FindClient(std::string_view client_version) const;
};

Result<Catalog> LoadCatalog(const Path& file);

int CompareVersionNames(std::string_view a, std::string_view b);

enum class RobloxState { kMissing, kCurrent, kAvailable, kRequired };

std::string_view StateName(RobloxState state);
// `installed` is empty when no runnable Roblox is installed, `newest`, the build Roblox serves, when it isn't known.
// Required once the installed build trails the newest by more than `required_after` versions, or is from a release Roblox
// took back.
RobloxState AssessRoblox(std::string_view installed, std::string_view newest, int required_after);
bool IsClientVersion(std::string_view text);
bool IsRobloxPayloadId(std::string_view text);

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_ROBLOX_CATALOG_H_
