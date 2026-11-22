// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/config/client_settings.h"

#include <system_error>
#include <utility>

#include "nightcap/config/fflags.h"
#include "nightcap/network/fleasion.h"
#include "nightcap/runtime/text_file.h"

namespace nightcap::config {

perf::FrameRate ToFrameRate(const FrameRateLimit& limit) {
  using Mode = perf::FrameRate::Mode;
  switch (limit.mode) {
    case FrameRateLimit::Mode::kDisplay: return {Mode::kDisplay, 0};
    case FrameRateLimit::Mode::kFixed: return {Mode::kFixed, limit.fixed_fps};
    case FrameRateLimit::Mode::kUnlimited: return {Mode::kUnlimited, 0};
    case FrameRateLimit::Mode::kUnmanaged: break;
  }
  return {};
}

ClientSettingsJson BuildClientSettings(const Settings& settings, const std::filesystem::path& fflags_file) {
  ClientSettingsJson result;
  const FflagsMergeResult fflags = LoadAndMergeFflagsFile(fflags_file);
  if (!fflags) {
    result.error = fflags.error;
    return result;
  }
  result.from_file = fflags.count;
  result.json = fflags.json;
  if (settings.fleasion.enabled) {
    auto merged = network::merge_fleasion_flags(result.json);
    if (!merged) {
      result.error = "integrations.fleasion: " + merged.error().message;
      return result;
    }
    result.json = std::move(*merged);
  }
  return result;
}

bool WriteClientSettingsFile(const std::filesystem::path& file, const std::string& json, std::string* error) {
  const Result<std::filesystem::path> temporary = runtime::WritePrivateTemporary(file, json);
  if (!temporary) {
    *error = temporary.error().message;
    return false;
  }
  std::error_code renamed;
  std::filesystem::rename(*temporary, file, renamed);
  if (!renamed) return true;
  std::filesystem::remove(*temporary, renamed);
  *error = "cannot replace " + file.string();
  return false;
}

}  // namespace nightcap::config
