// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPDATE_ROBLOX_UNPACK_H_
#define NIGHTCAP_UPDATE_ROBLOX_UNPACK_H_

#include <optional>
#include <string>

#include "update/roblox/payload.h"
#include "update/io/util.h"

namespace nightcap::update {

constexpr std::size_t kMaximumArchiveEntries = 100000;
constexpr std::uint64_t kMaximumUnpackedBytes = 2048 * kMiB;

struct UnpackRequest {
    Path archive;
    Path target_dir;
    std::string expected_version_name;
    std::string client_version;
    std::optional<std::string> expected_uuid;
    std::optional<std::string> expected_executable_sha256;
    std::string source = "roblox";
    bool listed = false;
    const ClientKind* kind = &kPlayerClient;
};

Result<PayloadMetadata> UnpackClientArchive(const UnpackRequest& request);
Result<std::string> PlistString(std::string_view plist, std::string_view key);

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_ROBLOX_UNPACK_H_
