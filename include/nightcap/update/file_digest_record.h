// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_UPDATE_FILE_DIGEST_RECORD_H_
#define NIGHTCAP_UPDATE_FILE_DIGEST_RECORD_H_

#include <filesystem>
#include <functional>
#include <string>

namespace nightcap::update {

inline constexpr char kFileDigestRecordDirectory[] = "file-digests";

std::string RememberedFileDigest(
    const std::filesystem::path& record_directory,
    const std::filesystem::path& path,
    const std::function<std::string()>& hash);

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_FILE_DIGEST_RECORD_H_
