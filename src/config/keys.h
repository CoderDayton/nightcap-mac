// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

// The one list of config.yaml keys. Loading, environment overrides and export
// all walk it, so a key is added in one place.

#ifndef NIGHTCAP_SRC_CONFIG_KEYS_H_
#define NIGHTCAP_SRC_CONFIG_KEYS_H_

#include <cstdint>
#include <span>
#include <string_view>

#include "nightcap/config/settings.h"

namespace nightcap::config::keys {

// How a value is checked. `rule` texts finish "<key> must be ...".
struct Flag {};
struct Whole {
  std::int64_t min;
  std::int64_t max;
  std::string_view rule;
};
struct Text {
  std::size_t max;
  bool may_be_empty;
};
struct NonEmpty {};
struct AbsolutePath {};
struct Snowflake {};
struct Verbatim {};
struct Rate {};
template <class E>
struct Named {
  E value;
  std::string_view name;
};
template <class E>
struct Names {
  std::span<const Named<E>> names;
};

inline constexpr Named<Theme> kThemes[] = {
    {Theme::kRoblox, "roblox"}, {Theme::kSystem, "system"}, {Theme::kLight, "light"}, {Theme::kDark, "dark"}};
inline constexpr Named<Vsync> kVsyncModes[] = {{Vsync::kAuto, "auto"}, {Vsync::kOn, "on"}, {Vsync::kOff, "off"}};
inline constexpr Named<PresentMode> kPresentModes[] = {{PresentMode::kAuto, "auto"},
                                                       {PresentMode::kFifo, "fifo"},
                                                       {PresentMode::kMailbox, "mailbox"},
                                                       {PresentMode::kImmediate, "immediate"}};
inline constexpr Named<GameMode> kGameModes[] = {{GameMode::kAuto, "auto"}, {GameMode::kOn, "on"}, {GameMode::kOff, "off"}};
inline constexpr Named<OverlayPosition> kOverlayPositions[] = {{OverlayPosition::kTopCenter, "top_center"},
                                                               {OverlayPosition::kTopRight, "top_right"},
                                                               {OverlayPosition::kBottomLeft, "bottom_left"},
                                                               {OverlayPosition::kBottomCenter, "bottom_center"},
                                                               {OverlayPosition::kBottomRight, "bottom_right"}};
inline constexpr Named<FleasionProxyMode> kFleasionProxyModes[] = {{FleasionProxyMode::kEnvironment, "env"},
                                                                   {FleasionProxyMode::kHosts, "hosts"}};

inline constexpr Whole kPositive{1, 0x7fffffff, "a positive integer"};
inline constexpr Whole kPort{1, 65535, "a port from 1 to 65535"};
inline constexpr Whole kMegabytes{0, INT64_MAX / (1024 * 1024), "a non-negative integer"};
inline constexpr Whole kLocationOffset{0, kMaximumOverlayLocationOffset, "a whole number from 0 to 200"};
inline constexpr Text kDeviceName{512, false};
inline constexpr Text kLabel{32, false};
inline constexpr Text kMessage{128, false};
inline constexpr Text kPresence{128, true};
inline constexpr Text kImage{512, true};

// Calls `key(path, variable, field, rule)` for every key Nightcap 1.0 reads.
// `S` is Settings or const Settings.
template <class S, class F>
void Visit(S& s, F&& key) {
  key("runtime.headless", "NIGHTCAP_HEADLESS", s.runtime.headless, Flag{});
  key("auth.use_libsecret", "NIGHTCAP_USE_LIBSECRET", s.auth.use_libsecret, Flag{});
  key("appearance.theme", "NIGHTCAP_THEME", s.appearance.theme, Names<Theme>{kThemes});
  key("graphics.frame_rate_limit", "NIGHTCAP_FRAME_RATE_LIMIT", s.graphics.frame_rate_limit, Rate{});
  key("graphics.vsync", "NIGHTCAP_VSYNC", s.graphics.vsync, Names<Vsync>{kVsyncModes});
  key("graphics.present_mode", "NIGHTCAP_PRESENT_MODE", s.graphics.present_mode, Names<PresentMode>{kPresentModes});
  key("assets.overlay", "NIGHTCAP_ASSET_OVERLAY", s.assets.overlay, Flag{});
  key("assets.texture_overrides", "NIGHTCAP_TEXTURE_OVERRIDES", s.assets.texture_overrides, Flag{});
  key("performance.memory_limit_mb", "NIGHTCAP_MEMORY_LIMIT_MB", s.performance.memory_limit_mb, kMegabytes);
  key("performance.gamemode", "NIGHTCAP_GAMEMODE", s.performance.gamemode, Names<GameMode>{kGameModes});
  key("performance.mangohud", "MANGOHUD", s.performance.mangohud, Flag{});
  key("audio.output_device", "NIGHTCAP_AUDIO_OUTPUT_DEVICE", s.audio.output_device, kDeviceName);
  key("audio.input_device", "NIGHTCAP_AUDIO_INPUT_DEVICE", s.audio.input_device, kDeviceName);
  key("input.raw_mouse", "NIGHTCAP_RAW_MOUSE", s.input.raw_mouse, Flag{});
  key("input.system_cursor", "NIGHTCAP_SYSTEM_CURSOR", s.input.system_cursor, Flag{});
  key("input.hardware_cursor", "NIGHTCAP_HARDWARE_CURSOR", s.input.hardware_cursor, Flag{});
  key("overlay.location", "NIGHTCAP_OVERLAY_LOCATION", s.overlay.location, Flag{});
  key("overlay.location_offset", "NIGHTCAP_OVERLAY_LOCATION_OFFSET", s.overlay.location_offset, kLocationOffset);
  key("overlay.fps", "NIGHTCAP_OVERLAY_FPS", s.overlay.fps, Flag{});
  key("overlay.ping", "NIGHTCAP_OVERLAY_PING", s.overlay.ping, Flag{});
  key("overlay.position", "NIGHTCAP_OVERLAY_POSITION", s.overlay.position, Names<OverlayPosition>{kOverlayPositions});
  key("window.width", "NIGHTCAP_WIN_WIDTH", s.window.width, kPositive);
  key("window.height", "NIGHTCAP_WIN_HEIGHT", s.window.height, kPositive);
  key("window.title", "NIGHTCAP_WIN_TITLE", s.window.title, NonEmpty{});
  key("window.high_dpi", "NIGHTCAP_WIN_HIGH_DPI", s.window.high_dpi, Flag{});
  key("network.use_system_proxy", "NIGHTCAP_USE_SYSTEM_PROXY", s.network.use_system_proxy, Flag{});
  key("network.proxy_host", "NIGHTCAP_HTTP_PROXY_HOST", s.network.proxy_host, Verbatim{});
  key("network.proxy_port", "NIGHTCAP_HTTP_PROXY_PORT", s.network.proxy_port, Verbatim{});
  key("network.proxy_scheme", "NIGHTCAP_HTTP_PROXY_SCHEME", s.network.proxy_scheme, Verbatim{});
  key("network.proxy_username", "NIGHTCAP_HTTP_PROXY_USERNAME", s.network.proxy_username, Verbatim{});
  key("network.proxy_password", "NIGHTCAP_HTTP_PROXY_PASSWORD", s.network.proxy_password, Verbatim{});
  key("network.ca_bundle", "NIGHTCAP_CA_BUNDLE", s.network.ca_bundle, AbsolutePath{});
  key("integrations.fleasion.enabled", "NIGHTCAP_FLEASION_ENABLED", s.fleasion.enabled, Flag{});
  key("integrations.fleasion.proxy_mode", "NIGHTCAP_FLEASION_PROXY_MODE", s.fleasion.proxy_mode,
      Names<FleasionProxyMode>{kFleasionProxyModes});
  key("integrations.fleasion.proxy_port", "NIGHTCAP_FLEASION_PROXY_PORT", s.fleasion.proxy_port, kPort);
  key("integrations.fleasion.clear_cache_on_launch", "NIGHTCAP_FLEASION_CLEAR_CACHE_ON_LAUNCH",
      s.fleasion.clear_cache_on_launch, Flag{});
  key("integrations.fleasion.ca_certificate", "NIGHTCAP_FLEASION_CA_CERTIFICATE", s.fleasion.ca_certificate,
      AbsolutePath{});
  auto& discord = s.discord_rpc;
  key("integrations.discord_rpc.enabled", "NIGHTCAP_DISCORD_RPC_ENABLED", discord.enabled, Flag{});
  key("integrations.discord_rpc.show_place_name", "NIGHTCAP_DISCORD_RPC_SHOW_PLACE_NAME", discord.show_place_name,
      Flag{});
  key("integrations.discord_rpc.show_elapsed_time", "NIGHTCAP_DISCORD_RPC_SHOW_ELAPSED_TIME",
      discord.show_elapsed_time, Flag{});
  key("integrations.discord_rpc.application_id", "NIGHTCAP_DISCORD_APPLICATION_ID", discord.application_id,
      Snowflake{});
  key("integrations.discord_rpc.join.enabled", "NIGHTCAP_DISCORD_RPC_JOIN_ENABLED", discord.join_enabled, Flag{});
  key("integrations.discord_rpc.join.public_servers_only", "NIGHTCAP_DISCORD_RPC_PUBLIC_SERVERS_ONLY",
      discord.public_servers_only, Flag{});
  key("integrations.discord_rpc.join.button_label", "NIGHTCAP_DISCORD_RPC_JOIN_BUTTON_LABEL",
      discord.join_button_label, kLabel);
  key("integrations.discord_rpc.text.browsing", "NIGHTCAP_DISCORD_RPC_TEXT_BROWSING", discord.text.browsing,
      kMessage);
  key("integrations.discord_rpc.text.joining", "NIGHTCAP_DISCORD_RPC_TEXT_JOINING", discord.text.joining, kMessage);
  key("integrations.discord_rpc.text.playing", "NIGHTCAP_DISCORD_RPC_TEXT_PLAYING", discord.text.playing, kMessage);
  key("integrations.discord_rpc.text.unknown_place", "NIGHTCAP_DISCORD_RPC_TEXT_UNKNOWN_PLACE",
      discord.text.unknown_place, kMessage);
  key("integrations.discord_rpc.text.title", "NIGHTCAP_DISCORD_RPC_TEXT_TITLE", discord.text.title, kPresence);
  key("integrations.discord_rpc.text.state", "NIGHTCAP_DISCORD_RPC_TEXT_STATE", discord.text.state, kPresence);
  key("integrations.discord_rpc.images.large", "NIGHTCAP_DISCORD_RPC_IMAGE_LARGE", discord.images.large, kImage);
  key("integrations.discord_rpc.images.large_text", "NIGHTCAP_DISCORD_RPC_IMAGE_LARGE_TEXT",
      discord.images.large_text, kPresence);
  key("integrations.discord_rpc.images.small", "NIGHTCAP_DISCORD_RPC_IMAGE_SMALL", discord.images.small, kImage);
  key("integrations.discord_rpc.images.small_text", "NIGHTCAP_DISCORD_RPC_IMAGE_SMALL_TEXT",
      discord.images.small_text, kPresence);
}

// Keys only Nightcap 0.x (the Android client) read. A 0.x file that sets them
// still loads; each is listed as ignored.
inline constexpr std::string_view kRetiredSections[] = {"device", "compatibility"};
inline constexpr std::string_view kRetiredKeys[] = {
    "runtime.roblox_library",          "graphics.backend",
    "graphics.texture_compression",    "graphics.smooth_texture_loading",
    "graphics.small_texture_upscale",  "performance.multithreaded_rendering",
    "performance.physics_worker_mode", "input.touch_enabled",
};

// Read by 0.x as a location overlay switch; off, notice or always.
inline constexpr std::string_view kLegacyServerInfo = "overlay.server_info";

}  // namespace nightcap::config::keys

#endif  // NIGHTCAP_SRC_CONFIG_KEYS_H_
