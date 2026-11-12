// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_SESSION_HTTPS_JSON_H_
#define NIGHTCAP_SESSION_HTTPS_JSON_H_

#include <atomic>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

namespace nightcap::session {

void EnsureCurlInitialized();
std::optional<nlohmann::json> GetHttpsJson(
    const std::string& url, const std::atomic<bool>* cancel = nullptr);

}

#endif
