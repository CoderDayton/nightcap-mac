// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_RUNTIME_CLIENT_SETTINGS_OVERRIDES_H_
#define NIGHTCAP_RUNTIME_CLIENT_SETTINGS_OVERRIDES_H_

#define JSON_NOEXCEPTION 1
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>

namespace nightcap::runtime {

void ApplyCrashReportOverrides(nlohmann::json& overrides);

inline bool ParseOverrides(std::string_view base_json, std::string* merged_json, std::string_view what,
                           nlohmann::json* overrides, std::string* error) {
  if (merged_json == nullptr) {
    if (error != nullptr) *error = std::string(what) + " client-settings output is required";
    return false;
  }
  *overrides = nlohmann::json::parse(base_json.empty() ? "{}" : base_json, nullptr, false, true);
  if (overrides->is_discarded() || !overrides->is_object()) {
    if (error != nullptr) *error = std::string(what) + " client-settings input must be a JSON object";
    return false;
  }
  return true;
}

}

#endif
