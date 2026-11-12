// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_UPDATE_CLIENT_BUNDLE_H_
#define NIGHTCAP_UPDATE_CLIENT_BUNDLE_H_

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "nightcap/update/compatibility_catalog.h"

namespace nightcap::update {

struct PreparedPayload {
  std::filesystem::path directory;
  std::string payload_id;
  std::string version_name;
  std::string client_version;
  std::string build_id;
  std::string error;

  explicit operator bool() const {
    return error.empty() && !directory.empty() && !payload_id.empty();
  }
};

struct ExpectedPayloadIdentity {
  std::string version_name;
  std::string client_version;
  // Set for a catalog-listed build: the executable's LC_UUID must match.
  std::optional<std::string> exact_build_id;
};

// Unpacks Roblox's Mac client zip into `workspace`/prepared and writes its
// roblox_payload.json. The bundle must name the expected version, and its
// executable must be an x86_64 Mach-O with an LC_UUID.
PreparedPayload PreparePayloadFromArchive(
    const std::filesystem::path& archive,
    const ExpectedPayloadIdentity& expected,
    const std::filesystem::path& workspace, std::string_view source);

ExpectedPayloadIdentity ExactPayloadIdentity(
    const SupportedPayloadProfile& profile);

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_CLIENT_BUNDLE_H_
