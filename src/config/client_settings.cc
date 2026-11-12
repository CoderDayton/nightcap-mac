// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/config/client_settings.h"

#include <system_error>
#include <utility>

#include "nightcap/config/fflags_file.h"
#include "nightcap/runtime/fleasion.h"
#include "nightcap/runtime/frame_rate_policy.h"
#include "nightcap/runtime/text_file.h"

namespace nightcap::config {

ClientSettingsJson BuildClientSettings(const Settings& settings, const std::filesystem::path& fflags_file) {
  ClientSettingsJson result;
  const FflagsMergeResult fflags = LoadAndMergeFflagsFile(fflags_file, "{}");
  if (!fflags.error.empty()) {
    result.error = fflags_file.string() + ": " + fflags.error;
    return result;
  }
  result.from_file = fflags.count;
  const runtime::FrameRatePolicy policy =
      runtime::ParseFrameRatePolicy(FrameRateLimitName(settings.graphics.frame_rate_limit));
  std::string error;
  if (!runtime::MergeFrameRateClientSettingsOverrides(policy, fflags.json, &result.json, &error)) {
    result.error = "graphics.frame_rate_limit: " + error;
    return result;
  }
  if (settings.fleasion.enabled) {
    std::string merged;
    if (!runtime::MergeFleasionClientSettingsOverrides(result.json, &merged, &error)) {
      result.error = "integrations.fleasion: " + error;
      return result;
    }
    result.json = std::move(merged);
  }
  return result;
}

bool WriteClientSettingsFile(const std::filesystem::path& file, const std::string& json, std::string* error) {
  const std::filesystem::path temporary = runtime::WritePrivateTemporary(file, json, error);
  if (temporary.empty()) return false;
  std::error_code renamed;
  std::filesystem::rename(temporary, file, renamed);
  if (!renamed) return true;
  std::filesystem::remove(temporary, renamed);
  *error = "cannot replace " + file.string();
  return false;
}

}  // namespace nightcap::config
