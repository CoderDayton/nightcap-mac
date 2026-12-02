// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/config/settings.h"

#include <charconv>

#ifndef NIGHTCAP_DISCORD_APPLICATION_ID
#define NIGHTCAP_DISCORD_APPLICATION_ID ""
#endif

namespace nightcap::config {

Settings::Settings() = default;

// The package maintainer may bundle a Discord application.
std::string DiscordApplicationId(const DiscordRpcSettings& discord) {
  constexpr std::string_view kBundled = NIGHTCAP_DISCORD_APPLICATION_ID;
  if (!discord.application_id.empty() && discord.application_id != kBundled) return discord.application_id;
  return std::string(discord.app == DiscordApp::kRoblox ? kRobloxDiscordApplicationId : kBundled);
}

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

std::optional<network::Proxy> FixedProxy(const NetworkSettings& network) {
  if (!network.proxy_host || !network.proxy_port) return std::nullopt;
  return network::parse_proxy({.scheme = network.proxy_scheme.value_or("http"),
                               .host = *network.proxy_host,
                               .port = *network.proxy_port,
                               .username = network.proxy_username.value_or(""),
                               .password = network.proxy_password.value_or("")});
}

std::optional<network::Proxy> EffectiveProxy(const Settings& settings) {
  if (settings.fleasion.enabled && settings.fleasion.proxy_mode == FleasionProxyMode::kEnvironment) {
    const std::string port = std::to_string(settings.fleasion.proxy_port);
    return network::parse_proxy({.scheme = "http", .host = "127.0.0.1", .port = port, .username = {}, .password = {}});
  }
  return FixedProxy(settings.network);
}

}  // namespace nightcap::config
