// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_RUNTIME_FLEASION_H_
#define NIGHTCAP_RUNTIME_FLEASION_H_

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "nightcap/runtime/environment.h"

namespace nightcap::runtime {

struct FleasionTrust {
  std::filesystem::path certificate;
  std::filesystem::path base_bundle;
  std::filesystem::path bundle;
  // Certificates read from `base_bundle`, Fleasion's own included.
  int base_certificates = 0;
  std::string error;
  explicit operator bool() const { return error.empty(); }
};

// Where Fleasion keeps its CA certificate.
std::filesystem::path DefaultFleasionCertificate(const Environment& environment, const std::filesystem::path& home);

// Reads certificates only; never Fleasion's private key.
FleasionTrust PrepareFleasionTrust(const std::filesystem::path& certificate, const std::filesystem::path& base_bundle,
                                   const std::filesystem::path& bundle);

// The flags Fleasion needs, under any `base_json` already sets.
bool MergeFleasionClientSettingsOverrides(std::string_view base_json, std::string* merged_json, std::string* error);

// True when something accepts TCP connections on 127.0.0.1:`port` within
// `timeout_ms`. Env mode needs Fleasion's proxy up before Roblox starts.
bool FleasionProxyReachable(int port, int timeout_ms);

// Whether Sober is deployed in the system or user Flatpak installation.
// On Linux, Fleasion's Env Proxy mode refuses to start without it. Unknown
// inside Nightcap's own Flatpak, which cannot see the host's installations.
std::optional<bool> SoberInstalled(const Environment& environment, const std::filesystem::path& home,
                                   const std::filesystem::path& system_flatpak = "/var/lib/flatpak");

}

#endif
