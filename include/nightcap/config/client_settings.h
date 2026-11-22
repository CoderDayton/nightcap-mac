// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_CONFIG_CLIENT_SETTINGS_H_
#define NIGHTCAP_CONFIG_CLIENT_SETTINGS_H_

#include <cstddef>
#include <filesystem>
#include <string>

#include "nightcap/config/settings.h"
#include "nightcap/perf/frame_rate.h"

namespace nightcap::config {

// fflags.json with what config.yaml asks of the client merged in.
struct ClientSettingsJson {
  std::string json;
  std::size_t from_file = 0;
  std::string error;

  explicit operator bool() const { return error.empty(); }
};

perf::FrameRate ToFrameRate(const FrameRateLimit& limit);

// A setting that needs a flag fflags.json sets to something else is an
// error, not a silent choice between them.
ClientSettingsJson BuildClientSettings(const Settings& settings, const std::filesystem::path& fflags_file);

// Writes `json` to `file` in one step, mode 0600.
bool WriteClientSettingsFile(const std::filesystem::path& file, const std::string& json, std::string* error);

}  // namespace nightcap::config

#endif  // NIGHTCAP_CONFIG_CLIENT_SETTINGS_H_
