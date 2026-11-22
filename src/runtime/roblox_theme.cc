// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/runtime/roblox_theme.h"

#define JSON_NOEXCEPTION 1
#include <nlohmann/json.hpp>

#include "nightcap/runtime/text_file.h"

namespace nightcap::runtime {
namespace {

constexpr std::size_t kMaximumPolicyFile = 8 * 1024 * 1024;

nlohmann::json ReadObject(const std::filesystem::path& file) {
  const TextRead read = ReadTextFile(file, true, kMaximumPolicyFile);
  if (!read || read.missing || read.text.size() > kMaximumPolicyFile) return {};
  nlohmann::json value = nlohmann::json::parse(read.text, nullptr, false, true);
  return value.is_object() ? value : nlohmann::json{};
}

// JSON encoded in a string, twice.
nlohmann::json CachedPolicy(const std::filesystem::path& app_storage) {
  const nlohmann::json storage = ReadObject(app_storage);
  const auto configuration = storage.find("AppConfiguration");
  if (configuration == storage.end() || !configuration->is_string()) return {};
  const nlohmann::json policies =
      nlohmann::json::parse(configuration->get_ref<const std::string&>(), nullptr, false, true);
  if (!policies.is_object()) return {};
  const auto policy = policies.find("GUAC:-1:app-policy");
  if (policy == policies.end() || !policy->is_string()) return {};
  nlohmann::json value = nlohmann::json::parse(policy->get_ref<const std::string&>(), nullptr, false, true);
  return value.is_object() ? value : nlohmann::json{};
}

}  // namespace

bool MergeThemeClientSettingsOverride(std::string_view theme, const std::filesystem::path& app_storage,
                                      const std::filesystem::path& default_policy, std::string_view base_json,
                                      std::string* merged_json, std::string* error) {
  if (theme != "light" && theme != "dark") {
    *error = "the theme must be light or dark";
    return false;
  }
  nlohmann::json overrides =
      nlohmann::json::parse(base_json.empty() ? std::string_view("{}") : base_json, nullptr, false, true);
  if (overrides.is_discarded() || !overrides.is_object()) {
    *error = "client-settings overrides must be a JSON object";
    return false;
  }
  if (!overrides.contains(kAppPolicyOverrideFlag)) {
    nlohmann::json policy = CachedPolicy(app_storage);
    if (policy.is_null()) policy = ReadObject(default_policy);
    if (policy.is_null()) {
      *error = "no app policy to set the theme in: " + default_policy.string();
      return false;
    }
    policy["ForceTheme"] = theme;
    overrides[std::string(kAppPolicyOverrideFlag)] = policy.dump();
  }
  *merged_json = overrides.dump();
  return true;
}

}  // namespace nightcap::runtime
