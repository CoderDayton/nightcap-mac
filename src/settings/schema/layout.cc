// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/settings/layout.h"

#include <algorithm>
#include <cstddef>

namespace nightcap::settings {
namespace {

using Keys = std::span<const std::string_view>;

template <std::size_t N>
constexpr Keys At(const std::string_view (&keys)[N], std::size_t first, std::size_t count = 1) {
  return Keys(keys).subspan(first, count);
}

constexpr std::string_view kFrameKeys[] = {"graphics.frame_rate_limit", "graphics.vsync", "graphics.present_mode"};
constexpr Row kFrameRows[] = {
    {.keys = At(kFrameKeys, 0), .label = "Limit", .unit = "fps"}, {.keys = At(kFrameKeys, 1)}, {.keys = At(kFrameKeys, 2)}};

constexpr std::string_view kWindowKeys[] = {"window.width", "window.height", "window.high_dpi", "window.title"};
constexpr Row kWindowRows[] = {
    {.keys = At(kWindowKeys, 0, 2), .label = "Starting size", .joiner = "×"},
    {.keys = At(kWindowKeys, 2), .hint = "Sharper, but slower"},
    {.keys = At(kWindowKeys, 3), .hint = "Roblox", .short_text = true}};

constexpr std::string_view kThemeKeys[] = {"appearance.theme"};
constexpr Row kThemeRows[] = {{.keys = At(kThemeKeys, 0)}};

constexpr std::string_view kUpscaleKeys[] = {"graphics.upscaler", "graphics.render_scale"};
constexpr Row kUpscaleRows[] = {{.keys = At(kUpscaleKeys, 0)},
                                {.keys = At(kUpscaleKeys, 1), .label = "Render scale", .unit = "%"}};

constexpr std::string_view kSmoothKeys[] = {"graphics.anti_aliasing", "graphics.sharpness"};
constexpr Row kSmoothRows[] = {{.keys = At(kSmoothKeys, 0), .section = "Smoothing"},
                               {.keys = At(kSmoothKeys, 1), .label = "Amount", .unit = "%", .section = "Sharpening"}};

constexpr std::string_view kBloomKeys[] = {"graphics.bloom", "graphics.bloom_threshold"};
constexpr Row kBloomRows[] = {{.keys = At(kBloomKeys, 0), .label = "Strength", .unit = "%", .zero_label = "Off"},
                              {.keys = At(kBloomKeys, 1), .label = "Threshold", .unit = "%"}};

constexpr std::string_view kInputKeys[] = {"input.system_cursor", "input.controller_deadzone"};
constexpr Row kInputRows[] = {{.keys = At(kInputKeys, 0), .hint = "Your desktop's arrow and text cursors"},
                              {.keys = At(kInputKeys, 1), .hint = "For sticks that drift", .unit = "%", .zero_label = "Off"}};

constexpr std::string_view kTuningKeys[] = {"graphics.renderer",    "performance.cull_small_shadows",
                                            "performance.encode_thread", "performance.gamemode",
                                            "performance.cpu_cores", "performance.memory_limit_mb"};
constexpr Row kTuningRows[] = {
    {.keys = At(kTuningKeys, 0), .hint = "Applies the next time the game starts", .section = "Rendering"},
    {.keys = At(kTuningKeys, 1), .hint = "Steadier frame rate; small or far-off objects lose their shadows",
     .section = "Rendering"},
    {.keys = At(kTuningKeys, 2), .hint = "Automatic uses it with 4 or more CPU threads", .section = "Rendering"},
    {.keys = At(kTuningKeys, 3), .section = "System"},
    {.keys = At(kTuningKeys, 4), .hint = "Fastest cores first; applies the next time the game starts",
     .zero_label = "All", .section = "System"},
    {.keys = At(kTuningKeys, 5), .unit = "MiB", .zero_label = "Off", .section = "System"}};

constexpr std::string_view kGpuKeys[] = {"graphics.gpu"};
constexpr Row kGpuRows[] = {{.keys = At(kGpuKeys, 0)}};

constexpr std::string_view kAudioKeys[] = {"audio.output_device", "audio.input_device"};
constexpr Row kAudioRows[] = {{.keys = At(kAudioKeys, 0), .label = "Output"}, {.keys = At(kAudioKeys, 1), .label = "Input"}};

constexpr std::string_view kSkyKeys[] = {"sky", "sky_library"};
constexpr Row kSkyRows[] = {{.keys = At(kSkyKeys, 0)}, {.keys = At(kSkyKeys, 1)}};
constexpr std::string_view kFontKeys[] = {"font"};
constexpr Row kFontRows[] = {{.keys = At(kFontKeys, 0)}};

constexpr std::string_view kLocationKeys[] = {"overlay.location_offset"};
constexpr Row kLocationRows[] = {
    {.keys = At(kLocationKeys, 0), .hint = "12 lines it up with the top bar", .unit = "px"}};

constexpr std::string_view kStatsKeys[] = {"overlay.fps", "overlay.ping", "overlay.position",
                                           "overlay.update_interval_ms", "performance.mangohud"};
constexpr Row kStatsRows[] = {
    {.keys = At(kStatsKeys, 0), .section = "Nightcap"},
    {.keys = At(kStatsKeys, 1), .section = "Nightcap"},
    {.keys = At(kStatsKeys, 2), .section = "Nightcap"},
    {.keys = At(kStatsKeys, 3), .section = "Nightcap"},
    {.keys = At(kStatsKeys, 4), .hint = "Overlay on Vulkan; MangoHud must be installed", .section = "MangoHud"}};

constexpr std::string_view kFilesKeys[] = {"assets.overlay", "asset_folder", "assets.texture_overrides",
                                           "textures_folder"};
constexpr Row kFilesRows[] = {
    {.keys = At(kFilesKeys, 0), .hint = "Cursors, fonts and sky from the asset folder", .section = "Assets"},
    {.keys = At(kFilesKeys, 1), .label = "Asset folder", .section = "Assets"},
    {.keys = At(kFilesKeys, 2), .hint = "Replacement PNGs from the textures folder", .section = "Textures"},
    {.keys = At(kFilesKeys, 3), .label = "Textures folder", .section = "Textures"}};

constexpr std::string_view kProxyKeys[] = {"network.use_system_proxy", "network.proxy", "network.proxy_scheme",
                                           "network.proxy_username", "network.proxy_password"};
constexpr Row kProxyRows[] = {
    {.keys = At(kProxyKeys, 0), .label = "System proxy", .hint = "Follow the desktop's proxy instead of a fixed one"},
    {.keys = At(kProxyKeys, 1), .label = "Address", .hint = "host:port", .section = "Fixed proxy"},
    {.keys = At(kProxyKeys, 2), .label = "Type", .section = "Fixed proxy"},
    {.keys = At(kProxyKeys, 3), .label = "Username", .hint = "Leave empty if the proxy has no login",
     .section = "Login"},
    {.keys = At(kProxyKeys, 4), .label = "Password", .section = "Login"}};

constexpr std::string_view kCertificateKeys[] = {"network.ca_bundle"};
constexpr Row kCertificateRows[] = {{.keys = At(kCertificateKeys, 0), .label = "CA bundle", .hint = "The system's certificates"}};

constexpr std::string_view kFleasionKeys[] = {"integrations.fleasion.proxy_mode", "integrations.fleasion.proxy_port",
                                              "integrations.fleasion.ca_certificate",
                                              "integrations.fleasion.clear_cache_on_launch"};
constexpr Row kFleasionRows[] = {
    {.keys = At(kFleasionKeys, 0), .hint = "Match the mode set in Fleasion", .section = "Connection"},
    {.keys = At(kFleasionKeys, 1), .section = "Connection"},
    {.keys = At(kFleasionKeys, 2), .hint = "Fleasion's own, in ~/.config/Fleasion", .section = "Replacements"},
    {.keys = At(kFleasionKeys, 3), .label = "Clear cache on launch",
     .hint = "Loads new replacements; Roblox downloads assets again", .section = "Replacements"}};

constexpr std::string_view kPresenceKeys[] = {
    "integrations.discord_rpc.show_place_name", "integrations.discord_rpc.show_elapsed_time",
    "integrations.discord_rpc.game_status",     "integrations.discord_rpc.app",
    "integrations.discord_rpc.application_id"};
constexpr Row kPresenceRows[] = {
    {.keys = At(kPresenceKeys, 0), .label = "Experience name", .hint = "Show the experience you're in",
     .section = "Shown"},
    {.keys = At(kPresenceKeys, 1), .label = "Elapsed time", .section = "Shown"},
    {.keys = At(kPresenceKeys, 2), .label = "Game status", .hint = "Text and images a game sends", .section = "Shown"},
    {.keys = At(kPresenceKeys, 3), .hint = "Roblox shows as Roblox itself", .section = "Discord app"},
    {.keys = At(kPresenceKeys, 4), .label = "Own app ID", .hint = "Replaces the app above",
     .section = "Discord app"}};

constexpr std::string_view kJoinKeys[] = {"integrations.discord_rpc.join.public_servers_only",
                                          "integrations.discord_rpc.join.button_label"};
constexpr Row kJoinRows[] = {
    {.keys = At(kJoinKeys, 0), .label = "Public only", .hint = "Never share a private or reserved server"},
    {.keys = At(kJoinKeys, 1), .label = "Label", .short_text = true}};

constexpr std::string_view kTextKeys[] = {
    "integrations.discord_rpc.text.title",   "integrations.discord_rpc.text.playing",
    "integrations.discord_rpc.text.state",   "integrations.discord_rpc.text.browsing",
    "integrations.discord_rpc.text.joining", "integrations.discord_rpc.text.unknown_place"};
constexpr Row kTextRows[] = {{.keys = At(kTextKeys, 0)}, {.keys = At(kTextKeys, 1)}, {.keys = At(kTextKeys, 2)},
                             {.keys = At(kTextKeys, 3)}, {.keys = At(kTextKeys, 4)}, {.keys = At(kTextKeys, 5)}};

constexpr std::string_view kImageKeys[] = {
    "integrations.discord_rpc.images.large", "integrations.discord_rpc.images.large_text",
    "integrations.discord_rpc.images.small", "integrations.discord_rpc.images.small_text"};
constexpr Row kImageRows[] = {{.keys = At(kImageKeys, 0)}, {.keys = At(kImageKeys, 1)}, {.keys = At(kImageKeys, 2)},
                              {.keys = At(kImageKeys, 3)}};

constexpr std::string_view kHeadsetKeys[] = {"vr.mode", "vr.runtime", "vr.spatial_toolbar"};
constexpr Row kHeadsetRows[] = {{.keys = At(kHeadsetKeys, 0)},
                                 {.keys = At(kHeadsetKeys, 1)},
                                 {.keys = At(kHeadsetKeys, 2), .hint = "Off keeps the older bottom bar",
                                  .section = "Roblox's VR menus"}};
constexpr std::string_view kVrImageKeys[] = {"vr.render_scale", "vr.frame_rate_limit", "vr.srgb"};
constexpr Row kVrImageRows[] = {{.keys = At(kVrImageKeys, 0), .unit = "%"},
                                {.keys = At(kVrImageKeys, 1), .label = "Limit", .unit = "fps"},
                                {.keys = At(kVrImageKeys, 2)}};
constexpr std::string_view kVrBodyKeys[] = {"vr.hand_pose", "vr.hand_pitch", "vr.world_scale"};
constexpr Row kVrBodyRows[] = {{.keys = At(kVrBodyKeys, 0)},
                               {.keys = At(kVrBodyKeys, 1), .unit = "°"},
                               {.keys = At(kVrBodyKeys, 2), .unit = "%"}};

constexpr std::string_view kLauncherKeys[] = {"launcher.open_game_directly", "launcher.after_play",
                                             "launcher.server_history", "launcher.check_servers",
                                             "launcher.remove_closed_servers", "launcher.play_time",
                                             "launcher.system_title_bar", "launcher.corner_radius",
                                             "launcher.window_opacity", "launcher.desktop_colors",
                                             "launcher.text_size", "launcher.reopen_after_game"};
constexpr Row kLauncherRows[] = {
    {.keys = At(kLauncherKeys, 0), .label = "Skip the launcher", .hint = "The app menu entry starts the game",
     .section = "Starting"},
    {.keys = At(kLauncherKeys, 1), .label = "After Play", .section = "Starting"},
    {.keys = At(kLauncherKeys, 11), .label = "Reopen when the game closes", .hint = "Crashes included",
     .section = "Starting"},
    {.keys = At(kLauncherKeys, 9), .label = "Desktop colors", .hint = "Your desktop's mode and accent",
     .section = "Window"},
    {.keys = At(kLauncherKeys, 6), .label = "System title bar", .hint = "Your desktop's, in place of Nightcap's",
     .section = "Window"},
    {.keys = At(kLauncherKeys, 7), .label = "Corner rounding", .unit = "px", .zero_label = "Square",
     .section = "Window"},
    {.keys = At(kLauncherKeys, 8), .label = "Opacity", .unit = "%", .section = "Window"},
    {.keys = At(kLauncherKeys, 10), .label = "Text size", .unit = "%", .section = "Window"},
    {.keys = At(kLauncherKeys, 2), .label = "Servers kept", .unit = "servers", .section = "Server list"},
    {.keys = At(kLauncherKeys, 3), .label = "Check servers", .hint = "Asks Roblox if they're still running",
     .section = "Server list"},
    {.keys = At(kLauncherKeys, 4), .label = "Remove closed", .hint = "Once a check finds one closed",
     .section = "Server list"},
    {.keys = At(kLauncherKeys, 5), .label = "Count play time", .hint = "Time in each game, on Servers",
     .section = "Server list"}};
constexpr std::string_view kUpdateKeys[] = {"updates.automatic", "updates.nightcap_automatic"};
constexpr Row kUpdateRows[] = {
    {.keys = At(kUpdateKeys, 0), .label = "Update Roblox", .hint = "When the launcher opens; off waits for Download"},
    {.keys = At(kUpdateKeys, 1), .label = "Update Nightcap", .hint = "When the launcher opens; off waits for Update"}};
constexpr std::string_view kSignInKeys[] = {"auth.keyring"};
constexpr Row kSignInRows[] = {
    {.keys = At(kSignInKeys, 0), .label = "Keyring", .hint = "Keep the Roblox sign-in in your desktop keyring"}};
constexpr std::string_view kStorageKeys[] = {"roblox_cache", "config_folder"};
constexpr Row kStorageRows[] = {{.keys = At(kStorageKeys, 0), .label = "Roblox cache"},
                                {.keys = At(kStorageKeys, 1), .label = "Config folder"}};
constexpr std::string_view kRuntimeKeys[] = {"runtime.headless", "runtime.app_menu_entry"};
constexpr Row kRuntimeRows[] = {
    {.keys = At(kRuntimeKeys, 0), .label = "No window", .hint = "For testing; the game can't be seen or played"},
    {.keys = At(kRuntimeKeys, 1), .label = "In the app menu", .hint = "This AppImage, and the Roblox links it opens",
     .appimage_only = true}};

constexpr auto kPlain = GroupKind::kSettings;

constexpr Group kGraphics[] = {
    {"frame_rate", "Frame rate", "Roblox setting leaves the cap to the in-game menu", kFrameRows, {}, kPlain,
     "Frames"},
    {"upscaling", "Upscaling", "Draws the 3D world smaller for speed and rebuilds it at full size", kUpscaleRows,
     {}, kPlain, "Image quality"},
    {"anti_aliasing", "Edges and detail", "Smooths and sharpens the 3D world; menus and text stay as they are",
     kSmoothRows, {}, kPlain, "Image quality"},
    {"bloom", "Bloom", "The glow Roblox draws around bright and neon parts", kBloomRows, {}, kPlain,
     "Image quality"},
    {"gpu", "Graphics card", "For computers with more than one", kGpuRows, {}, GroupKind::kGpu, "Performance"},
    {"performance", "Tuning", "How Nightcap and your system spend their time while you play", kTuningRows, {},
     kPlain, "Performance"}};
constexpr Group kGame[] = {
    {"window", "Window", "Size and sharpness when the game opens", kWindowRows, {}, kPlain, "Display"},
    {"input", "Input", "Mouse, keyboard and controller", kInputRows, {}, kPlain, "Controls"},
    {"stats", "Stats overlay", "Frame rate and ping while you play", kStatsRows, {}, kPlain, "Overlays"},
    {"location", "Server location", "A popup at the top centre after joining", kLocationRows, "overlay.location",
     kPlain, "Overlays"}};
constexpr Group kVisuals[] = {
    {"theme", "Theme", "Light or dark menus in Roblox; System follows your desktop", kThemeRows, {}, kPlain, "Look"},
    {"sky", "Sky", "Applies the next time Nightcap starts", kSkyRows, {}, GroupKind::kSky, "In game"},
    {"font", "Font", "One font for Roblox's menus and games", kFontRows, {}, GroupKind::kFont, "In game"},
    {"cursors", "Cursors", "Click one to pick a PNG. Applies the next time Nightcap starts", {}, {},
     GroupKind::kCursors, "In game"},
    {"files", "Custom files", "Your own assets and textures in place of Roblox's", kFilesRows, {}, kPlain,
     "Your files"}};
constexpr Group kSounds[] = {
    {"audio", "Audio devices", "What Roblox plays and records through", kAudioRows, {}, GroupKind::kAudio},
    {"character_sounds", "Character sounds", "OGG, MP3 or WAV. Applies the next time Nightcap starts", {}, {},
     GroupKind::kSounds}};
constexpr Group kNetwork[] = {
    {"proxy", "Proxy", "Route Roblox through an HTTP or SOCKS5 proxy", kProxyRows},
    {"certificates", "Certificates", "CAs Roblox trusts besides the system ones, as one PEM file", kCertificateRows},
    {"fleasion", "Fleasion", "Trust Fleasion's certificate without editing Roblox files", kFleasionRows,
     "integrations.fleasion.enabled", GroupKind::kFleasion}};
constexpr Group kDiscord[] = {
    {"presence", "Rich Presence", "Shows what you play. Never signs in to Discord or reads a token", kPresenceRows,
     "integrations.discord_rpc.enabled", GroupKind::kPresence},
    {"join", "Join button", "Lets friends open the experience you're in", kJoinRows,
     "integrations.discord_rpc.join.enabled"},
    {"text", "Text", "A line whose value is missing is left out", kTextRows, {}, GroupKind::kTemplates},
    {"images", "Images", "An https URL, {place_icon}, or an image key from Nightcap's or your own app", kImageRows, {},
     GroupKind::kTemplates}};
[[maybe_unused]] constexpr Group kVr[] = {
    {"headset", "Headset", "Applies the next time Nightcap starts", kHeadsetRows},
    {"vr_image", "Image", "What the headset shows, and how fast", kVrImageRows},
    {"vr_body", "Hands and scale", "How your movements reach the game", kVrBodyRows}};
constexpr Group kSystem[] = {
    {"launcher", "Launcher", "What the app menu entry opens, and the server list", kLauncherRows, {}, kPlain,
     "Launcher"},
    {"updates", "Updates", "Roblox stops old builds from joining after a while", kUpdateRows, {},
     GroupKind::kUpdates, "Account and updates"},
    {"sign_in", "Sign-in", "Where the Roblox sign-in is kept", kSignInRows, {}, kPlain, "Account and updates"},
    {"app_icon", "App icon", "What your app menu and taskbar show for Nightcap", {}, {}, GroupKind::kAppIcon,
     "Desktop"},
    {"links", "Roblox links", "What opens roblox-player: and roblox: links from the website", {}, {},
     GroupKind::kLinks, "Desktop"},
    {"runtime", "Runtime", "How Nightcap starts", kRuntimeRows, {}, kPlain, "Desktop"},
    {"storage", "Storage", "Downloaded game assets and Nightcap's own files", kStorageRows, {}, GroupKind::kStorage,
     "Files and logs"},
    {"logs", "Logs", "What Nightcap wrote the last time it ran", {}, {}, GroupKind::kLogs, "Files and logs"}};

constexpr Page kPages[] = {
    {"game", "Game", "The window, your controls and what shows over the game", "game", kGame, PageKind::kSettings,
     "Play"},
    {"graphics", "Graphics", "Frame rate, image quality and performance", "display", kGraphics,
     PageKind::kSettings, "Play"},
#ifdef NIGHTCAP_HAS_VR
    {"vr", "VR", "Play in an OpenXR headset", "headset", kVr, PageKind::kSettings, "Play"},
#endif
    {"visuals", "Visuals", "Theme, sky, font, cursors and your own files", "look", kVisuals, PageKind::kSettings,
     "Personalize"},
    {"sounds", "Sounds", "Audio devices and your own sounds in place of Roblox's", "sound", kSounds,
     PageKind::kSettings, "Personalize"},
    {"network", "Network", "How Roblox reaches the internet", "network", kNetwork, PageKind::kSettings, "Online"},
    {"discord", "Discord", "What Discord shows while you play", "discord", kDiscord, PageKind::kSettings, "Online"},
    {"fflags", "FFlags", "The flags Roblox starts with", "flag", {}, PageKind::kFlags, "Advanced"},
    {"system", "System", "Launcher, updates, sign-in, app icon, storage and logs", "system", kSystem, PageKind::kSettings,
     "Advanced"},
};

}

std::span<const Page> Layout() { return kPages; }

const Page* FindPage(std::string_view id) {
  const auto found = std::ranges::find(kPages, id, &Page::id);
  return found == std::end(kPages) ? nullptr : &*found;
}

Placement FindPlacement(std::string_view key) {
  for (const Page& page : kPages) {
    for (const Group& group : page.groups) {
      if (group.switch_key == key) return {&page, &group, nullptr};
      for (const Row& row : group.rows) {
        if (std::ranges::find(row.keys, key) != row.keys.end()) return {&page, &group, &row};
      }
    }
  }
  return {};
}

}
