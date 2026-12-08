// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPDATE_ROBLOX_APPROVAL_H_
#define NIGHTCAP_UPDATE_ROBLOX_APPROVAL_H_

#include <array>
#include <string>

#include "update/roblox/payload.h"
#include "update/io/util.h"

namespace nightcap::update {

struct RuntimeIdentity {
    std::string sha256;
    std::string build_id;
};

struct ApprovalInput {
    PayloadMetadata metadata;
    std::string canonical_executable;
    RuntimeIdentity runtime;
    std::array<std::string, 2> log_sha256;
    std::int64_t epoch = 0;
};

Result<RuntimeIdentity> ReadRuntimeIdentity(const Path& binary);
Result<std::string> WriteApproval(const Path& data_root, const ApprovalInput& input);
Result<void> ValidateApproval(const Path& data_root, const std::string& approval_path, const PayloadMetadata& metadata,
                              const std::string& canonical_executable);
bool IsApprovalPathShape(std::string_view approval_path, std::string_view payload_id);

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_ROBLOX_APPROVAL_H_
