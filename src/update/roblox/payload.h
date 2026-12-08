// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPDATE_ROBLOX_PAYLOAD_H_
#define NIGHTCAP_UPDATE_ROBLOX_PAYLOAD_H_

#include <string>

#include "update/io/tree_hash.h"
#include "update/io/util.h"

namespace nightcap::update {

constexpr std::uint64_t kPayloadMetadataLimit = 1 * kMiB;
constexpr char kExecutableInApp[] = "Contents/MacOS/RobloxPlayer";
constexpr char kMetadataName[] = "roblox_payload.json";

struct PayloadMetadata {
    std::string version_name;
    std::string client_version;
    std::string macho_uuid;
    std::string executable_sha256;
    std::string tree_sha256;
    std::uint64_t file_count = 0;
    std::string source;
    std::string imported_at;
    std::string compatibility_status;
    std::string file_sha256;

    std::string payload_id() const { return client_version + "-" + macho_uuid; }
    nlohmann::json ToJson() const;
};

Path ExecutablePath(const Path& payload_dir);
Result<void> CheckLayout(const Path& payload_dir);
Result<PayloadMetadata> ReadPayloadMetadata(const Path& payload_dir);
Result<std::string> CachedSha256(const Path& file, const Path& cache_dir);
Result<void> VerifyExecutable(const Path& payload_dir, const PayloadMetadata& metadata, const Path& digest_cache);
Result<void> VerifyPayloadFull(const Path& payload_dir, const PayloadMetadata& metadata);
std::string PayloadFingerprint(const PayloadMetadata& metadata);

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_ROBLOX_PAYLOAD_H_
