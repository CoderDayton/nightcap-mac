// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/config/settings.h"

#include <charconv>

#ifndef NIGHTCAP_DISCORD_APPLICATION_ID
#define NIGHTCAP_DISCORD_APPLICATION_ID ""
#endif

namespace nightcap::config {

// The package maintainer may bundle a Discord application.
Settings::Settings() { discord_rpc.application_id = NIGHTCAP_DISCORD_APPLICATION_ID; }

std::optional<FrameRateLimit> ParseFrameRateLimit(std::string_view value) {
  using Mode = FrameRateLimit::Mode;
  if (value.empty() || value == "-1") return FrameRateLimit{};
  if (value == "display") return FrameRateLimit{Mode::kDisplay, 0};
  if (value == "unlimited") return FrameRateLimit{Mode::kUnlimited, 0};
  int fps = 0;
  const auto [end, failure] = std::from_chars(value.data(), value.data() + value.size(), fps);
  if (failure == std::errc() && end == value.data() + value.size() && fps > 0) return FrameRateLimit{Mode::kFixed, fps};
  return std::nullopt;
}

std::string FrameRateLimitName(const FrameRateLimit& limit) {
  switch (limit.mode) {
    case FrameRateLimit::Mode::kUnmanaged: return "-1";
    case FrameRateLimit::Mode::kDisplay: return "display";
    case FrameRateLimit::Mode::kUnlimited: return "unlimited";
    case FrameRateLimit::Mode::kFixed: return std::to_string(limit.fixed_fps);
  }
  return "-1";
}

std::optional<runtime::NetworkProxyConfig> EffectiveProxy(const Settings& settings) {
  if (settings.fleasion.enabled && settings.fleasion.proxy_mode == FleasionProxyMode::kEnvironment) {
    return runtime::ParseNetworkProxyConfig("127.0.0.1", std::to_string(settings.fleasion.proxy_port));
  }
  const NetworkSettings& network = settings.network;
  if (!network.proxy_host || !network.proxy_port) return std::nullopt;
  return runtime::ParseNetworkProxyConfig(*network.proxy_host, *network.proxy_port,
                                          network.proxy_scheme.value_or("http"), network.proxy_username.value_or(""),
                                          network.proxy_password.value_or(""));
}

}  // namespace nightcap::config
