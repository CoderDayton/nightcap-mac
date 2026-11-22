// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_RUNTIME_ROBLOX_THEME_H_
#define NIGHTCAP_RUNTIME_ROBLOX_THEME_H_

#include <filesystem>
#include <string>
#include <string_view>

namespace nightcap::runtime {

inline constexpr std::string_view kAppPolicyOverrideFlag = "FStringAppConfigurationOverrideAppPolicy";

// Sets `theme` ("light" or "dark") as the app's ForceTheme through
// kAppPolicyOverrideFlag, which replaces the whole app policy, so it carries
// the policy the client last cached in `app_storage` or else the bundle's
// `default_policy`. A flag `base_json` already sets is kept.
bool MergeThemeClientSettingsOverride(std::string_view theme, const std::filesystem::path& app_storage,
                                      const std::filesystem::path& default_policy, std::string_view base_json,
                                      std::string* merged_json, std::string* error);

}  // namespace nightcap::runtime

#endif  // NIGHTCAP_RUNTIME_ROBLOX_THEME_H_
