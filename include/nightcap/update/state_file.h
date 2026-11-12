// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_UPDATE_STATE_FILE_H_
#define NIGHTCAP_UPDATE_STATE_FILE_H_

#include <filesystem>
#include <nlohmann/json.hpp>

namespace nightcap::update {

nlohmann::json ReadStateFile(const std::filesystem::path& path);
bool WriteStateFile(const std::filesystem::path& path,
                    const nlohmann::json& document);

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_STATE_FILE_H_
