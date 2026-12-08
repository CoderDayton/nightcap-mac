// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPDATE_NIGHTCAP_RELEASE_H_
#define NIGHTCAP_UPDATE_NIGHTCAP_RELEASE_H_

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "update/io/util.h"
#include "update/nightcap/install_method.h"

namespace nightcap::update {

inline constexpr char kSumsAsset[] = "SHA256SUMS";
inline constexpr char kSumsSignatureAsset[] = "SHA256SUMS.sig";

struct ReleaseAsset {
    std::string name;
    std::string url;
    std::uint64_t size = 0;
};

struct NightcapRelease {
    std::string version;
    std::string page;
    std::vector<ReleaseAsset> assets;

    const ReleaseAsset* Find(std::string_view name) const;
};

// GitHub's /releases/latest answer. Drafts, prereleases and tags other than vX.Y.Z are refused.
Result<NightcapRelease> ParseLatestRelease(std::string_view body);

// X.Y.Z only; nullopt when either side is not one.
std::optional<int> CompareVersions(std::string_view a, std::string_view b);

// The release file that replaces this install, or nullopt when the release has none for it.
std::optional<std::string> AssetNameFor(const InstallMethod& method, std::string_view version);

// `sha256sum` output: "<64 hex>  <name>" lines.
Result<std::map<std::string, std::string>> ParseSums(std::string_view text);

// `signature` is the raw 64 bytes `openssl pkeyutl -sign -rawin` writes.
Result<void> VerifyEd25519(std::string_view message, std::string_view signature, std::string_view public_key_pem);

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_NIGHTCAP_RELEASE_H_
