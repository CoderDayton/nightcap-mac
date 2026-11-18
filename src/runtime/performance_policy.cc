// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/runtime/performance_policy.h"

#include "client_settings_overrides.h"

namespace nightcap::runtime {

bool MergeRuntimeClientSettingsOverrides(std::string_view base_json, std::string* merged_json, std::string* error) {
  nlohmann::json overrides;
  if (!ParseOverrides(base_json, merged_json, "runtime", &overrides, error)) return false;
  ApplyCrashReportOverrides(overrides);
  overrides["DFFlagVoiceChatSkipPermissionCheckForTests"] = "False";
  overrides["FFlagVoiceChatSkipPermissionCheckForTests"] = "False";
  overrides["FFlagDebugDisableAppUpdateChecks2"] = "True";
  overrides["DFFlagDebugDisableAppUpdateChecks2"] = "True";
  overrides["FFlagEnableMacBackgroundAppUpdate"] = "False";
  overrides["DFFlagEnableMacBackgroundAppUpdate"] = "False";
  *merged_json = overrides.dump();
  return true;
}

}
