// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPDATE_STATE_FILE_H_
#define NIGHTCAP_UPDATE_STATE_FILE_H_

#include <functional>

#include "update/io/util.h"

namespace nightcap::update {

constexpr std::uint64_t kStateFileLimit = 1 * kMiB;

nlohmann::json LoadStateOrEmpty(const Path& path);
Result<void> UpdateState(const Path& path, const std::function<void(nlohmann::json&)>& change);

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_STATE_FILE_H_
