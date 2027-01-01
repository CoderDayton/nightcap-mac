// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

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
// "#rrggbb", or empty.
struct Color {};
struct Verbatim {};
struct Rate {};
// "off", or a name from BindableKeys.
struct Bind {};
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
inline constexpr Named<Vsync> kVsyncModes[] = {{Vsync::kOn, "on"}, {Vsync::kOff, "off"}};
inline constexpr Named<AntiAliasing> kAntiAliasings[] = {
    {AntiAliasing::kOff, "off"}, {AntiAliasing::kTaa, "taa"}, {AntiAliasing::kSmaa, "smaa"}};
inline constexpr Named<PresentMode> kPresentModes[] = {
    {PresentMode::kAuto, "auto"},
    {PresentMode::kFifo, "fifo"},
    {PresentMode::kMailbox, "mailbox"},
    {PresentMode::kImmediate, "immediate"}};
inline constexpr Named<Upscaler> kUpscalers[] = {
    {Upscaler::kOff, "off"}, {Upscaler::kSgsr2, "sgsr2"}, {Upscaler::kFsr3, "fsr3"}};
inline constexpr Named<GameMode> kGameModes[] = {{GameMode::kAuto, "auto"}, {GameMode::kOff, "off"}};
inline constexpr Named<EncodeThread> kEncodeThreads[] = {
    {EncodeThread::kAuto, "auto"}, {EncodeThread::kOn, "on"}, {EncodeThread::kOff, "off"}};
inline constexpr Named<Renderer> kRenderers[] = {
    {Renderer::kAuto, "auto"}, {Renderer::kMetal, "metal"}, {Renderer::kOpenGl, "opengl"}};
inline constexpr Named<OverlayPosition> kOverlayPositions[] = {
    {OverlayPosition::kTopCenter, "top_center"},
    {OverlayPosition::kTopRight, "top_right"},
    {OverlayPosition::kBottomLeft, "bottom_left"},
    {OverlayPosition::kBottomCenter, "bottom_center"},
    {OverlayPosition::kBottomRight, "bottom_right"}};
// The overlay wakes every 250 ms, so only whole steps of it are offered.
inline constexpr Named<int> kOverlayIntervals[] = {
    {250, "250"}, {500, "500"}, {1000, "1000"}, {2000, "2000"}, {4000, "4000"}};
inline constexpr Named<KeysStyle> kKeysStyles[] = {
    {KeysStyle::kKeycaps, "keycaps"}, {KeysStyle::kOutline, "outline"}, {KeysStyle::kPill, "pill"}};
inline constexpr Named<KeysPreset> kKeysPresets[] = {
    {KeysPreset::kMovement, "movement"}, {KeysPreset::kAction, "action"}, {KeysPreset::kFull, "full"}};
inline constexpr Named<KeysMouse> kKeysMice[] = {
    {KeysMouse::kOff, "off"}, {KeysMouse::kClicks, "clicks"}, {KeysMouse::kMovement, "movement"}};
inline constexpr Named<KeysDevice> kKeysDevices[] = {
    {KeysDevice::kAuto, "auto"}, {KeysDevice::kKeys, "keys"}, {KeysDevice::kController, "controller"}};
inline constexpr Named<KeysController> kKeysControllers[] = {
    {KeysController::kAuto, "auto"}, {KeysController::kXbox, "xbox"}, {KeysController::kPlayStation, "playstation"}};

inline constexpr Named<LauncherBackground> kLauncherBackgrounds[] = {
    {LauncherBackground::kNone, "none"},
    {LauncherBackground::kPicture, "picture"},
    {LauncherBackground::kScene, "scene"}};
inline constexpr Named<LauncherScene> kLauncherScenes[] = {
    {LauncherScene::kMoonrise, "moonrise"}, {LauncherScene::kAbyss, "abyss"},
    {LauncherScene::kHanami, "hanami"},     {LauncherScene::kSuminagashi, "suminagashi"},
    {LauncherScene::kRain, "rain"},         {LauncherScene::kFireflies, "fireflies"},
    {LauncherScene::kAurora, "aurora"},     {LauncherScene::kStarlight, "starlight"},
    {LauncherScene::kSkyline, "skyline"},   {LauncherScene::kLanterns, "lanterns"}};
inline constexpr Named<LauncherRenderer> kLauncherRenderers[] = {
    {LauncherRenderer::kAuto, "auto"}, {LauncherRenderer::kGpu, "gpu"}, {LauncherRenderer::kCpu, "cpu"}};
inline constexpr Named<BackgroundFit> kBackgroundFits[] = {
    {BackgroundFit::kFill, "fill"}, {BackgroundFit::kFit, "fit"}};

inline constexpr Named<DiscordApp> kDiscordApps[] = {
    {DiscordApp::kNightcap, "nightcap"}, {DiscordApp::kRoblox, "roblox"}};
inline constexpr Named<AfterPlay> kAfterPlay[] = {
    {AfterPlay::kKeep, "keep"}, {AfterPlay::kMinimize, "minimize"}, {AfterPlay::kClose, "close"}};
inline constexpr Named<VrMode> kVrModes[] = {{VrMode::kOff, "off"}, {VrMode::kOn, "on"}, {VrMode::kAuto, "auto"}};
inline constexpr Named<VrHandPose> kVrHandPoses[] = {{VrHandPose::kAim, "aim"}, {VrHandPose::kGrip, "grip"}};
inline constexpr Named<VrSrgb> kVrSrgbModes[] = {{VrSrgb::kAuto, "auto"}, {VrSrgb::kOn, "on"}, {VrSrgb::kOff, "off"}};

inline constexpr Named<TitleButtons> kTitleButtons[] = {{TitleButtons::kLeft, "left"}, {TitleButtons::kRight, "right"}};

inline constexpr Whole kPositive{1, 0x7fffffff, "a positive integer"};
inline constexpr Whole kPort{1, 65535, "a port from 1 to 65535"};
inline constexpr Whole kMegabytes{0, INT64_MAX / (1024 * 1024), "a non-negative integer"};
inline constexpr Whole kLocationOffset{0, kMaximumOverlayLocationOffset, "a whole number from 0 to 200"};
inline constexpr Whole kControllerDeadzone{0, kMaximumControllerDeadzone, "a whole number from 0 to 50"};
inline constexpr Text kDeviceName{512, false};
inline constexpr Text kLabel{32, false};
inline constexpr Text kMessage{128, false};
inline constexpr Text kPresence{128, true};
inline constexpr Text kImage{512, true};
inline constexpr Text kVrRuntime{4096, false};
inline constexpr Text kWrapper{4096, true};
inline constexpr Whole kRenderScale{25, 200, "a percentage from 25 to 200"};
inline constexpr Whole kWorldRenderScale{50, 100, "a percentage from 50 to 100"};
inline constexpr Whole kSharpness{0, 100, "a percentage from 0 to 100"};
inline constexpr Whole kBloom{0, 100, "a percentage from 0 to 100"};
inline constexpr Whole kBloomThreshold{0, 400, "a percentage from 0 to 400"};
inline constexpr Whole kWorldScale{25, 400, "a percentage from 25 to 400"};
inline constexpr Whole kHandPitch{-90, 90, "a whole number of degrees from -90 to 90"};
inline constexpr Whole kServerHistory{kMinimumServerHistory, kMaximumServerHistory, "a whole number from 0 to 100"};
inline constexpr Whole kCornerRadius{0, kMaximumCornerRadius, "a whole number of pixels from 0 to 20"};
inline constexpr Whole kWindowOpacity{kMinimumWindowOpacity, 100, "a percentage from 20 to 100"};
inline constexpr Whole kTextSize{kMinimumTextSize, kMaximumTextSize, "a percentage from 80 to 160"};
inline constexpr Whole kBackgroundDim{0, kMaximumBackgroundDim, "a percentage from 0 to 95"};
inline constexpr Whole kBackgroundBlur{0, kMaximumBackgroundBlur, "a whole number of pixels from 0 to 40"};
inline constexpr Whole kCpuCores{0, kMaximumCpuCores, "a whole number from 0 to 1024"};

// Calls `key(path, variable, field, rule)` for every key Nightcap 1.0 reads.
// `S` is Settings or const Settings.
template <class S, class F>
void Visit(S& s, F&& key) {
    key("runtime.headless", "NIGHTCAP_HEADLESS", s.runtime.headless, Flag{});
    key("runtime.app_menu_entry", "NIGHTCAP_APP_MENU_ENTRY", s.runtime.app_menu_entry, Flag{});
    key("runtime.do_not_disturb", "NIGHTCAP_DO_NOT_DISTURB", s.runtime.do_not_disturb, Flag{});
    key("launcher.open_game_directly", "NIGHTCAP_OPEN_GAME_DIRECTLY", s.launcher.open_game_directly, Flag{});
    key("launcher.after_play", "NIGHTCAP_AFTER_PLAY", s.launcher.after_play, Names<AfterPlay>{kAfterPlay});
    key("launcher.reopen_after_game", "NIGHTCAP_REOPEN_AFTER_GAME", s.launcher.reopen_after_game, Flag{});
    key("launcher.server_history", "NIGHTCAP_SERVER_HISTORY", s.launcher.server_history, kServerHistory);
    key("launcher.check_servers", "NIGHTCAP_CHECK_SERVERS", s.launcher.check_servers, Flag{});
    key("launcher.play_time", "NIGHTCAP_PLAY_TIME", s.launcher.play_time, Flag{});
    key("launcher.system_title_bar", "NIGHTCAP_SYSTEM_TITLE_BAR", s.launcher.system_title_bar, Flag{});
    key("launcher.corner_radius", "NIGHTCAP_CORNER_RADIUS", s.launcher.corner_radius, kCornerRadius);
    key("launcher.window_opacity", "NIGHTCAP_WINDOW_OPACITY", s.launcher.window_opacity, kWindowOpacity);
    key("launcher.text_size", "NIGHTCAP_TEXT_SIZE", s.launcher.text_size, kTextSize);
    key("launcher.desktop_colors", "NIGHTCAP_DESKTOP_COLORS", s.launcher.desktop_colors, Flag{});
    key("launcher.accent", "NIGHTCAP_LAUNCHER_ACCENT", s.launcher.accent, Color{});
    key("launcher.background", "NIGHTCAP_LAUNCHER_BACKGROUND", s.launcher.background,
        Names<LauncherBackground>{kLauncherBackgrounds});
    key("launcher.background_file", "NIGHTCAP_LAUNCHER_BACKGROUND_FILE", s.launcher.background_file, AbsolutePath{});
    key("launcher.background_fit", "NIGHTCAP_LAUNCHER_BACKGROUND_FIT", s.launcher.background_fit,
        Names<BackgroundFit>{kBackgroundFits});
    key("launcher.background_dim", "NIGHTCAP_LAUNCHER_BACKGROUND_DIM", s.launcher.background_dim, kBackgroundDim);
    key("launcher.background_blur", "NIGHTCAP_LAUNCHER_BACKGROUND_BLUR", s.launcher.background_blur, kBackgroundBlur);
    key("launcher.background_scene", "NIGHTCAP_LAUNCHER_BACKGROUND_SCENE", s.launcher.background_scene,
        Names<LauncherScene>{kLauncherScenes});
    key("launcher.blur_desktop", "NIGHTCAP_LAUNCHER_BLUR_DESKTOP", s.launcher.blur_desktop, Flag{});
    key("launcher.renderer", "NIGHTCAP_LAUNCHER_RENDERER", s.launcher.renderer,
        Names<LauncherRenderer>{kLauncherRenderers});
    key("launch.wrapper", "NIGHTCAP_LAUNCH_WRAPPER", s.launch.wrapper, kWrapper);
    key("launch.environment", "NIGHTCAP_LAUNCH_ENVIRONMENT", s.launch.environment, Verbatim{});
    key("auth.keyring", "NIGHTCAP_KEYRING", s.auth.keyring, Flag{});
    key("appearance.theme", "NIGHTCAP_THEME", s.appearance.theme, Names<Theme>{kThemes});
    key("graphics.frame_rate_limit", "NIGHTCAP_FRAME_RATE_LIMIT", s.graphics.frame_rate_limit, Rate{});
    key("graphics.vsync", "NIGHTCAP_VSYNC", s.graphics.vsync, Names<Vsync>{kVsyncModes});
    key("graphics.present_mode", "NIGHTCAP_PRESENT_MODE", s.graphics.present_mode, Names<PresentMode>{kPresentModes});
    key("graphics.upscaler", "NIGHTCAP_UPSCALER", s.graphics.upscaler, Names<Upscaler>{kUpscalers});
    key("graphics.render_scale", "NIGHTCAP_RENDER_SCALE", s.graphics.render_scale, kWorldRenderScale);
    key("graphics.sharpness", "NIGHTCAP_SHARPNESS", s.graphics.sharpness, kSharpness);
    key("graphics.anti_aliasing", "NIGHTCAP_ANTI_ALIASING", s.graphics.anti_aliasing,
        Names<AntiAliasing>{kAntiAliasings});
    key("graphics.bloom", "NIGHTCAP_BLOOM", s.graphics.bloom, kBloom);
    key("graphics.bloom_threshold", "NIGHTCAP_BLOOM_THRESHOLD", s.graphics.bloom_threshold, kBloomThreshold);
    key("graphics.gpu", "NIGHTCAP_VULKAN_DEVICE", s.graphics.gpu, kDeviceName);
    key("graphics.renderer", "NIGHTCAP_RENDERER", s.graphics.renderer, Names<Renderer>{kRenderers});
    key("assets.overlay", "NIGHTCAP_ASSET_OVERLAY", s.assets.overlay, Flag{});
    key("assets.texture_overrides", "NIGHTCAP_TEXTURE_OVERRIDES", s.assets.texture_overrides, Flag{});
    key("performance.memory_limit_mb", "NIGHTCAP_MEMORY_LIMIT_MB", s.performance.memory_limit_mb, kMegabytes);
    key("performance.gamemode", "NIGHTCAP_GAMEMODE", s.performance.gamemode, Names<GameMode>{kGameModes});
    key("performance.mangohud", "MANGOHUD", s.performance.mangohud, Flag{});
    key("performance.encode_thread", "NIGHTCAP_ENCODE_THREAD", s.performance.encode_thread,
        Names<EncodeThread>{kEncodeThreads});
    key("performance.cpu_cores", "NIGHTCAP_CPU_CORES", s.performance.cpu_cores, kCpuCores);
    key("audio.output_device", "NIGHTCAP_AUDIO_OUTPUT_DEVICE", s.audio.output_device, kDeviceName);
    key("audio.input_device", "NIGHTCAP_AUDIO_INPUT_DEVICE", s.audio.input_device, kDeviceName);
    key("input.system_cursor", "NIGHTCAP_SYSTEM_CURSOR", s.input.system_cursor, Flag{});
    key("input.controller_deadzone", "NIGHTCAP_CONTROLLER_DEADZONE", s.input.controller_deadzone, kControllerDeadzone);
    key("input.anti_afk", "NIGHTCAP_ANTI_AFK", s.input.anti_afk, Flag{});
    key("overlay.location", "NIGHTCAP_OVERLAY_LOCATION", s.overlay.location, Flag{});
    key("overlay.location_flag", "NIGHTCAP_OVERLAY_LOCATION_FLAG", s.overlay.location_flag, Flag{});
    key("overlay.location_offset", "NIGHTCAP_OVERLAY_LOCATION_OFFSET", s.overlay.location_offset, kLocationOffset);
    key("overlay.fps", "NIGHTCAP_OVERLAY_FPS", s.overlay.fps, Flag{});
    key("overlay.ping", "NIGHTCAP_OVERLAY_PING", s.overlay.ping, Flag{});
    key("overlay.position", "NIGHTCAP_OVERLAY_POSITION", s.overlay.position, Names<OverlayPosition>{kOverlayPositions});
    key("overlay.update_interval_ms", "NIGHTCAP_OVERLAY_UPDATE_INTERVAL_MS", s.overlay.update_interval_ms,
        Names<int>{kOverlayIntervals});
    key("overlay.edit_key", "NIGHTCAP_OVERLAY_EDIT_KEY", s.overlay.edit_key, Bind{});
    key("overlay.keys", "NIGHTCAP_OVERLAY_KEYS", s.overlay.keys, Flag{});
    key("overlay.keys_style", "NIGHTCAP_OVERLAY_KEYS_STYLE", s.overlay.keys_style, Names<KeysStyle>{kKeysStyles});
    key("overlay.keys_preset", "NIGHTCAP_OVERLAY_KEYS_PRESET", s.overlay.keys_preset, Names<KeysPreset>{kKeysPresets});
    key("overlay.keys_mouse", "NIGHTCAP_OVERLAY_KEYS_MOUSE", s.overlay.keys_mouse, Names<KeysMouse>{kKeysMice});
    key("overlay.keys_device", "NIGHTCAP_OVERLAY_KEYS_DEVICE", s.overlay.keys_device, Names<KeysDevice>{kKeysDevices});
    key("overlay.keys_controller", "NIGHTCAP_OVERLAY_KEYS_CONTROLLER", s.overlay.keys_controller,
        Names<KeysController>{kKeysControllers});
    key("window.width", "NIGHTCAP_WIN_WIDTH", s.window.width, kPositive);
    key("window.height", "NIGHTCAP_WIN_HEIGHT", s.window.height, kPositive);
    key("window.title", "NIGHTCAP_WIN_TITLE", s.window.title, NonEmpty{});
    key("window.high_dpi", "NIGHTCAP_WIN_HIGH_DPI", s.window.high_dpi, Flag{});
    key("window.close_on_leave", "NIGHTCAP_CLOSE_ON_LEAVE", s.window.close_on_leave, Flag{});
    key("network.use_system_proxy", "NIGHTCAP_USE_SYSTEM_PROXY", s.network.use_system_proxy, Flag{});
    key("network.proxy_host", "NIGHTCAP_HTTP_PROXY_HOST", s.network.proxy_host, Verbatim{});
    key("network.proxy_port", "NIGHTCAP_HTTP_PROXY_PORT", s.network.proxy_port, Verbatim{});
    key("network.proxy_scheme", "NIGHTCAP_HTTP_PROXY_SCHEME", s.network.proxy_scheme, Verbatim{});
    key("network.proxy_username", "NIGHTCAP_HTTP_PROXY_USERNAME", s.network.proxy_username, Verbatim{});
    key("network.proxy_password", "NIGHTCAP_HTTP_PROXY_PASSWORD", s.network.proxy_password, Verbatim{});
    key("network.ca_bundle", "NIGHTCAP_CA_BUNDLE", s.network.ca_bundle, AbsolutePath{});
    auto& discord = s.discord_rpc;
    key("integrations.discord_rpc.enabled", "NIGHTCAP_DISCORD_RPC_ENABLED", discord.enabled, Flag{});
    key("integrations.discord_rpc.show_place_name", "NIGHTCAP_DISCORD_RPC_SHOW_PLACE_NAME", discord.show_place_name,
        Flag{});
    key("integrations.discord_rpc.show_elapsed_time", "NIGHTCAP_DISCORD_RPC_SHOW_ELAPSED_TIME",
        discord.show_elapsed_time, Flag{});
    key("integrations.discord_rpc.game_status", "NIGHTCAP_DISCORD_RPC_GAME_STATUS", discord.game_status, Flag{});
    key("integrations.discord_rpc.app", "NIGHTCAP_DISCORD_APP", discord.app, Names<DiscordApp>{kDiscordApps});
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
    key("vr.mode", "NIGHTCAP_VR", s.vr.mode, Names<VrMode>{kVrModes});
    key("vr.runtime", "NIGHTCAP_VR_RUNTIME", s.vr.runtime, kVrRuntime);
    key("vr.render_scale", "NIGHTCAP_VR_RENDER_SCALE", s.vr.render_scale, kRenderScale);
    key("vr.frame_rate_limit", "NIGHTCAP_VR_FRAME_RATE_LIMIT", s.vr.frame_rate_limit, Rate{});
    key("vr.hand_pose", "NIGHTCAP_VR_HAND_POSE", s.vr.hand_pose, Names<VrHandPose>{kVrHandPoses});
    key("vr.hand_pitch", "NIGHTCAP_VR_HAND_PITCH", s.vr.hand_pitch, kHandPitch);
    key("vr.world_scale", "NIGHTCAP_VR_WORLD_SCALE", s.vr.world_scale, kWorldScale);
    key("vr.srgb", "NIGHTCAP_VR_SRGB", s.vr.srgb, Names<VrSrgb>{kVrSrgbModes});
    key("vr.spatial_toolbar", "NIGHTCAP_VR_SPATIAL_TOOLBAR", s.vr.spatial_toolbar, Flag{});
    key("studio.frame_rate_limit", "NIGHTCAP_STUDIO_FRAME_RATE_LIMIT", s.studio.frame_rate_limit, Rate{});
    key("studio.mac_title_bar", "NIGHTCAP_STUDIO_MAC_TITLE_BAR", s.studio.mac_title_bar, Flag{});
    key("studio.title_buttons", "NIGHTCAP_STUDIO_TITLE_BUTTONS", s.studio.title_buttons,
        Names<TitleButtons>{kTitleButtons});
}

// Keys only Nightcap 0.x (the Android client) read. A 0.x file that sets them
// still loads; each is listed as ignored.
inline constexpr std::string_view kRetiredSections[] = {"device", "compatibility"};
inline constexpr std::string_view kRetiredKeys[] = {
    "launcher.remove_closed_servers",
    "runtime.roblox_library",
    "graphics.backend",
    "graphics.texture_compression",
    "graphics.smooth_texture_loading",
    "graphics.small_texture_upscale",
    "performance.multithreaded_rendering",
    "performance.physics_worker_mode",
    "input.touch_enabled",
    "input.raw_mouse",
    "input.hardware_cursor",
};
// Keys an earlier Nightcap Mac release read, ignored and removed from the file like the ones above.
inline constexpr std::string_view kDroppedKeys[] = {
    "performance.cull_small_shadows",      "graphics.frame_generation",
    "integrations.fleasion.enabled",       "integrations.fleasion.proxy_mode",
    "integrations.fleasion.proxy_port",    "integrations.fleasion.clear_cache_on_launch",
    "integrations.fleasion.ca_certificate"};

struct KeyDoc {
    std::string_view path;
    std::string_view value;
    bool commented;
    std::string_view doc;
};

inline constexpr KeyDoc kKeyDocs[] = {
    {"runtime.headless", "false", false, "Run without a window, for tests and servers (default: false)."},
    {"runtime.app_menu_entry", "false", false,
     "Add the AppImage you run Nightcap from to the app menu, where it also opens\nRoblox links. Packages have their "
     "own entry (default: false)."},
    {"runtime.do_not_disturb", "false", true, "Remove pre-game annoyances (default: false)."},
    {"launcher.open_game_directly", "false", true,
     "Start the game from the app menu without the launcher window. Roblox links\nalways go straight to the game "
     "(default: false)."},
    {"launcher.after_play", "keep", true,
     "What the launcher does once the game window shows: keep, minimize (to the\ntray when the desktop has one) or "
     "close (default: keep)."},
    {"launcher.reopen_after_game", "false", true,
     "Bring the launcher back when the game closes, after minimize or close\n(default: false)."},
    {"launcher.server_history", "20", true,
     "How many past servers the launcher lists, 0 to 100; 0 keeps none and no play\ntime (default: 20)."},
    {"launcher.check_servers", "true", true,
     "Before Rejoin, ask Roblox whether the public server is still running, with your\nsign-in, and join another "
     "one if it has shut down (default: true)."},
    {"launcher.play_time", "true", true,
     "Count the time you spend in each game, shown on Servers. Kept on this computer\n(default: true)."},
    {"launcher.system_title_bar", "false", true,
     "Give the launcher your desktop's title bar in place of Nightcap's own\n(default: false)."},
    {"launcher.corner_radius", "7", true,
     "Round the launcher window's corners by this many pixels, 0 to 20, with\nNightcap's own title bar (default: 7)."},
    {"launcher.window_opacity", "100", true,
     "How solid the launcher's backgrounds are, 50 to 100 percent, or down to 20 with\nGlass. Text and buttons stay "
     "solid (default: 100)."},
    {"launcher.text_size", "100", true,
     "The launcher's text and controls, 80 to 160 percent of the size it picks for\nthe screen (default: 100)."},
    {"launcher.desktop_colors", "false", true,
     "Give the launcher your desktop's light or dark mode and accent in place of\nNightcap's dark grey and purple "
     "(default: false)."},
    {"launcher.accent", "", true,
     "The launcher's accent as #rrggbb, over the palette's own. Empty keeps the\npalette's (default: empty)."},
    {"launcher.background", "none", true,
     "What lies under the launcher's own background: none, picture or scene\n(default: none)."},
    {"launcher.background_file", "/home/user/Pictures/wallpaper.png", true,
     "The picture behind the launcher's pages: PNG, JPEG, WebP or GIF, as an\nabsolute path (default: none)."},
    {"launcher.background_fit", "fill", true,
     "fill covers the page area and crops the picture; fit shows all of it\n(default: fill)."},
    {"launcher.background_dim", "70", true,
     "How strongly the launcher's own background covers the picture, 0 to 95\npercent (default: 70)."},
    {"launcher.background_blur", "0", true, "Blurs the picture, 0 to 40 pixels (default: 0)."},
    {"launcher.background_scene", "moonrise", true,
     "The animated scene: moonrise, abyss, hanami, suminagashi, rain,\nfireflies, aurora, starlight, skyline or "
     "lanterns (default: moonrise)."},
    {"launcher.blur_desktop", "false", true,
     "Glass: asks the desktop to blur what shows through the window when\nWindow opacity is below 100 (default: "
     "false)."},
    {"launcher.renderer", "auto", true,
     "How the launcher draws: auto, gpu or cpu. auto uses the GPU only for a\nscene (default: auto)."},
    {"launch.wrapper", "", true,
     "Programs the game starts through, as a command line, such as gamemoderun or\ngamescope -f --. %command% marks "
     "where Nightcap goes; without it, Nightcap\ngoes last (default: empty)."},
    {"launch.environment", "MESA_SHADER_CACHE_MAX_SIZE=4G", true,
     "Variables the game starts with, one NAME=value a line; a line starting with #\nis switched off (default: none)."},
    {"auth.keyring", "false", false,
     "Keep the Roblox sign-in in the desktop keyring (GNOME Keyring, KWallet or\nKeePassXC); false keeps it in a "
     "private file (default: false)."},
    {"appearance.theme", "roblox", false,
     "Roblox's theme: system, light or dark. Kept in step with the in-game choice;\nsystem follows your "
     "desktop. roblox takes the in-game choice (default: roblox)."},
    {"graphics.frame_rate_limit", "-1", true,
     "Frame rate cap. -1 leaves it to the in-game menu; display matches the screen;\nunlimited removes the cap; "
     "a positive number caps it there (default: -1)."},
    {"graphics.vsync", "off", true, "Line frames up with the display to stop tearing, on or off (default: off)."},
    {"graphics.present_mode", "auto", true,
     "How frames reach the screen, auto, fifo, mailbox or immediate (default: auto)."},
    {"graphics.upscaler", "off", false, "Draw the 3D world smaller and upscale it, off, sgsr2 or fsr3 (default: off)."},
    {"graphics.render_scale", "67", false,
     "With an upscaler: the percentage of the window's width and height the 3D\nworld is drawn at, 50 to 100; "
     "the GUI stays sharp (default: 67)."},
    {"graphics.sharpness", "0", false,
     "How much the 3D world is sharpened, 20 to 100, or 0 for off. An upscaler or\nanti-aliasing keeps it on, "
     "at 80 when this is 0 (default: 0)."},
    {"graphics.anti_aliasing", "off", false,
     "Smooth the 3D world's edges at full size while the upscaler is off:\noff, smaa or taa (default: off)."},
    {"graphics.bloom", "100", false,
     "How strong the glow around bright and neon parts is, 0 to 100 percent of\nwhat each game sets; 0 is off "
     "(default: 100)."},
    {"graphics.bloom_threshold", "0", false,
     "Only parts brighter than this percentage of white glow, 0 to 400; 0 keeps\neach game's own threshold (default: "
     "0)."},
    {"graphics.gpu", "auto", false,
     "The GPU to render on: auto, a name, or name@id from the Settings list; auto\nprefers a discrete GPU (default: "
     "auto)."},
    {"graphics.renderer", "auto", false,
     "How the game draws: auto, metal (through Vulkan) or opengl. auto uses Metal\nunless your FFlags prefer "
     "OpenGL; NIGHTCAP_METAL wins over it (default: auto)."},
    {"assets.overlay", "true", false, "Use your files in the asset folder (default: true)."},
    {"assets.texture_overrides", "true", false, "Use the texture override folder (default: true)."},
    {"performance.memory_limit_mb", "0", false,
     "Memory cap for the client in MiB; 0 means no cap. On an 8 GB machine,\n3072 is a cautious start "
     "(default: 0)."},
    {"performance.gamemode", "auto", false, "Ask Feral GameMode for more speed, auto or off (default: auto)."},
    {"performance.mangohud", "false", false, "Show the MangoHud overlay (default: false)."},
    {"performance.encode_thread", "auto", false,
     "Turn the client's draw calls into Vulkan on a second thread, auto, on or off.\nauto uses it with 4 or more "
     "CPU threads (default: auto)."},
    {"performance.cpu_cores", "0", false,
     "How many CPU threads the game may run on, fastest cores first, and the count\nRoblox is told; 0 is all "
     "of them (default: 0)."},
    {"audio.output_device", "default", false,
     "Sound output, default, id:<n> from the Settings list, or a device name\n(default: default)."},
    {"audio.input_device", "default", false,
     "Microphone, default, id:<n>, a device name, or disabled (default: default)."},
    {"input.system_cursor", "false", false,
     "Use the desktop's own arrow, hand and text cursors in place of Roblox's (default: false)."},
    {"input.controller_deadzone", "0", false,
     "How far a controller stick moves, 0 to 50 percent, before it counts. For\nsticks that drift; Roblox's own "
     "deadzone still applies (default: 0)."},
    {"input.anti_afk", "false", false,
     "Tap Scroll Lock after 10 minutes without input, so Roblox doesn't kick you for\nbeing idle (default: false)."},
    {"overlay.location", "false", false,
     "After joining, show where the server is. This downloads lists of Roblox\nservers and asks ipinfo.io "
     "about servers on neither (default: false)."},
    {"overlay.location_flag", "false", false,
     "Show the country's flag in that popup instead of its code (default: false)."},
    {"overlay.location_offset", "12", false, "Distance of that popup from the top, 0 to 200 pixels (default: 12)."},
    {"overlay.fps", "false", false, "Show the frame rate (default: false)."},
    {"overlay.ping", "false", false, "Show the ping (default: false)."},
    {"overlay.position", "bottom_left", false,
     "Corner for the frame rate and ping, top_center, top_right, bottom_left,\nbottom_center or bottom_right "
     "(default: bottom_left)."},
    {"overlay.update_interval_ms", "500", false,
     "How often the frame rate and ping change, in milliseconds: 250, 500, 1000,\n2000 or 4000 (default: 500)."},
    {"overlay.edit_key", "f8", false,
     "Key or mouse button that lets you move and resize the overlays, such as f8,\nleft_alt or mouse_4, or off "
     "(default: f8)."},
    {"overlay.keys", "false", false, "Show the keys, mouse and controller buttons you press (default: false)."},
    {"overlay.keys_style", "keycaps", false, "How they look: keycaps, outline or pill (default: keycaps)."},
    {"overlay.keys_preset", "action", false,
     "Which keys: movement (WASD, Space), action (also Q, E, Shift, Ctrl) or full\n(also 1 to 4, Tab, R, F) "
     "(default: action)."},
    {"overlay.keys_mouse", "movement", false,
     "What the mouse shows beside them: off, clicks, or movement for clicks and\nmovement (default: movement)."},
    {"overlay.keys_device", "auto", false,
     "Which device it shows: keys (keyboard and mouse), controller, or auto for\nwhichever was used last (default: "
     "auto)."},
    {"overlay.keys_controller", "auto", false,
     "Which controller it draws: xbox, playstation, or auto for the one you use\n(default: auto)."},
    {"window.width", "1280", false, "Window width in pixels (default: 1280)."},
    {"window.height", "720", false, "Window height in pixels (default: 720)."},
    {"window.title", "Roblox", false, "Window title (default: Roblox)."},
    {"window.high_dpi", "false", false, "Render at the display's full pixel density (default: false)."},
    {"window.close_on_leave", "false", true,
     "Close Roblox when you leave a game instead of going back to Roblox's home.\nA teleport doesn't count "
     "(default: false)."},
    {"network.use_system_proxy", "false", false,
     "Use the desktop's proxy settings; leave false to set a proxy below\n(default: false)."},
    {"network.proxy_host", "127.0.0.1", true, "A fixed proxy host and port, set together (default: none)."},
    {"network.proxy_port", "8080", true, ""},
    {"network.proxy_scheme", "http", true, "Proxy kind, http or socks5 (default: http)."},
    {"network.proxy_username", "user", true, "Proxy sign-in, set together (default: none)."},
    {"network.proxy_password", "password", true, ""},
    {"network.ca_bundle", "/home/user/.config/nightcap/cacert.pem", true,
     "Extra certificate authorities, as an absolute path to a PEM file (default: none)."},
    {"integrations.discord_rpc.enabled", "true", false, "Show what you play on Discord (default: true)."},
    {"integrations.discord_rpc.show_place_name", "true", false, "Name the experience (default: true)."},
    {"integrations.discord_rpc.show_elapsed_time", "true", false, "Show the time played (default: true)."},
    {"integrations.discord_rpc.game_status", "true", false,
     "Let a game set its own status text and images (default: true)."},
    {"integrations.discord_rpc.app", "nightcap", false,
     "Which Discord app shows your status, nightcap or roblox (default: nightcap)."},
    {"integrations.discord_rpc.application_id", "123456789012345678", true,
     "Your own Discord application, by its ID; it replaces the app above\n(default: none)."},
    {"integrations.discord_rpc.join.enabled", "true", false, "Offer a join button on Discord (default: true)."},
    {"integrations.discord_rpc.join.public_servers_only", "true", false,
     "Offer it only in public servers (default: true)."},
    {"integrations.discord_rpc.join.button_label", "Join Server", true, "Button text (default: Join Server)."},
    {"integrations.discord_rpc.text.browsing", "Idle", true,
     "Status text. {place_name}, {place_icon} and {creator_name} are filled in;\na line that comes out empty is "
     "left out."},
    {"integrations.discord_rpc.text.joining", "Joining an experience", true, ""},
    {"integrations.discord_rpc.text.playing", "Playing {place_name}", true, ""},
    {"integrations.discord_rpc.text.unknown_place", "Unknown experience", true, ""},
    {"integrations.discord_rpc.text.title", "Roblox", true, ""},
    {"integrations.discord_rpc.text.state", "by {creator_name}", true, ""},
    {"integrations.discord_rpc.images.large", "{place_icon}", true,
     "Images, an https URL or an asset key of the application. Roblox's app has\nno asset keys, so only URLs "
     "show there. The small image shows only beside\na large one."},
    {"integrations.discord_rpc.images.large_text", "{place_name}", true, ""},
    {"integrations.discord_rpc.images.small", "roblox_small", true, ""},
    {"integrations.discord_rpc.images.small_text", "Roblox", true, ""},
    {"vr.mode", "off", false,
     "OpenXR VR, off, on or auto. auto starts in VR when an OpenXR runtime reports\na headset (default: off)."},
    {"vr.runtime", "auto", false,
     "OpenXR runtime, auto, steamvr, monado, wivrn, or an absolute path to a\nruntime manifest. XR_RUNTIME_JSON wins "
     "over it (default: auto)."},
    {"vr.render_scale", "100", false,
     "Eye image size as a percentage of the headset's recommended size, 25 to 200\n(default: 100)."},
    {"vr.frame_rate_limit", "-1", true,
     "Frame rate cap in VR, a positive number; anything else lets the headset pace\nframes (default: -1)."},
    {"vr.hand_pose", "aim", false, "Which controller pose the hands follow, aim or grip (default: aim)."},
    {"vr.hand_pitch", "0", false, "Degrees added to Roblox's own hand pitch, -90 to 90 (default: 0)."},
    {"vr.world_scale", "100", false, "Scales head, hand and eye movement, as a percentage, 25 to 400\n(default: 100)."},
    {"vr.srgb", "auto", false,
     "Eye images as sRGB, auto, on or off. auto uses sRGB, except on SteamVR\n(default: auto)."},
    {"vr.spatial_toolbar", "true", false,
     "Use Roblox's floating VR toolbar in games instead of the bottom bar\n(default: true)."},
    {"studio.frame_rate_limit", "-1", true,
     "Studio's frame rate cap. -1 runs at the screen's rate unless Studio's own\nsettings hold a cap; display, "
     "unlimited or a positive number replace that (default: -1)."},
    {"studio.mac_title_bar", "false", false,
     "Replace the desktop's frame around Studio with a Mac's buttons beside its\nFile menu (default: false)."},
    {"studio.title_buttons", "left", false,
     "Which side the Mac title bar's buttons are on, left or right\n(default: left)."},
};

inline constexpr std::string_view kNoDefaultInSettings[] = {
    "graphics.frame_rate_limit", "graphics.present_mode",
    "network.proxy_host",        "network.proxy_port",
    "network.proxy_username",    "network.proxy_password",
    "network.ca_bundle",         "integrations.discord_rpc.application_id",
    "vr.frame_rate_limit",       "launcher.background_file",
    "launch.environment",        "studio.frame_rate_limit",
};

// Read by 0.x as the VR switch; true or false.
inline constexpr std::string_view kLegacyVrEnabled = "vr.enabled";

// Read by 0.x as a location overlay switch; off, notice or always.
inline constexpr std::string_view kLegacyServerInfo = "overlay.server_info";

inline constexpr std::string_view kLegacyUseLibsecret = "auth.use_libsecret";
// graphics.sharpness does this now; files that still set it load without a warning.
inline constexpr std::string_view kLegacySharpenAlone = "graphics.sharpen_without_upscaler";

inline constexpr std::string_view kOtherOwnersKeys[] = {"updates.automatic", "updates.nightcap_automatic"};

}  // namespace nightcap::config::keys

#endif  // NIGHTCAP_SRC_CONFIG_KEYS_H_
