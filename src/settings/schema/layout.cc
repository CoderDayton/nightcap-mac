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

constexpr std::string_view kWindowKeys[] = {"window.high_dpi", "window.width", "window.height", "window.title",
                                            "appearance.theme"};
constexpr Row kWindowRows[] = {
    {.keys = At(kWindowKeys, 0), .hint = "Sharper, but slower"},
    {.keys = At(kWindowKeys, 1, 2), .label = "Starting size", .joiner = "×"},
    {.keys = At(kWindowKeys, 3), .hint = "Roblox", .short_text = true},
    {.keys = At(kWindowKeys, 4)}};

constexpr std::string_view kUpscaleKeys[] = {"graphics.upscaler", "graphics.render_scale"};
constexpr Row kUpscaleRows[] = {{.keys = At(kUpscaleKeys, 0)},
                                {.keys = At(kUpscaleKeys, 1), .label = "Render scale", .unit = "%"}};

constexpr std::string_view kSmoothKeys[] = {"graphics.anti_aliasing", "graphics.sharpen_without_upscaler",
                                            "graphics.sharpness"};
constexpr Row kSmoothRows[] = {
    {.keys = At(kSmoothKeys, 0)}, {.keys = At(kSmoothKeys, 1)}, {.keys = At(kSmoothKeys, 2), .unit = "%"}};

constexpr std::string_view kBloomKeys[] = {"graphics.bloom", "graphics.bloom_threshold"};
constexpr Row kBloomRows[] = {{.keys = At(kBloomKeys, 0), .label = "Strength", .unit = "%", .zero_label = "Off"},
                              {.keys = At(kBloomKeys, 1), .label = "Threshold", .unit = "%"}};

constexpr std::string_view kInputKeys[] = {"input.system_cursor", "input.controller_deadzone"};
constexpr Row kInputRows[] = {{.keys = At(kInputKeys, 0), .hint = "Your desktop's arrow and text cursors"},
                              {.keys = At(kInputKeys, 1), .hint = "For sticks that drift", .unit = "%", .zero_label = "Off"}};

constexpr std::string_view kTuningKeys[] = {"performance.gamemode", "performance.mangohud",
                                            "performance.cull_small_shadows", "performance.encode_thread",
                                            "performance.memory_limit_mb"};
constexpr Row kTuningRows[] = {
    {.keys = At(kTuningKeys, 0)},
    {.keys = At(kTuningKeys, 1), .hint = "Overlay on Vulkan; MangoHud must be installed"},
    {.keys = At(kTuningKeys, 2), .hint = "Fewer shadow draws in crowds"},
    {.keys = At(kTuningKeys, 3), .hint = "Automatic uses it with 4 or more CPU threads"},
    {.keys = At(kTuningKeys, 4), .unit = "MiB", .zero_label = "Off"}};

constexpr std::string_view kAudioKeys[] = {"audio.output_device", "audio.input_device"};
constexpr Row kAudioRows[] = {{.keys = At(kAudioKeys, 0), .label = "Output"}, {.keys = At(kAudioKeys, 1), .label = "Input"}};

constexpr std::string_view kSkyKeys[] = {"sky", "sky_library"};
constexpr Row kSkyRows[] = {{.keys = At(kSkyKeys, 0)}, {.keys = At(kSkyKeys, 1)}};
constexpr std::string_view kFontKeys[] = {"font"};
constexpr Row kFontRows[] = {{.keys = At(kFontKeys, 0)}};

constexpr std::string_view kLocationKeys[] = {"overlay.location_offset"};
constexpr Row kLocationRows[] = {
    {.keys = At(kLocationKeys, 0), .hint = "12 lines it up with the top bar", .unit = "px"}};

constexpr std::string_view kStatsKeys[] = {"overlay.fps", "overlay.ping", "overlay.position"};
constexpr Row kStatsRows[] = {{.keys = At(kStatsKeys, 0)}, {.keys = At(kStatsKeys, 1)}, {.keys = At(kStatsKeys, 2)}};

constexpr std::string_view kFilesKeys[] = {"assets.overlay", "assets.texture_overrides", "asset_folder",
                                           "textures_folder"};
constexpr Row kFilesRows[] = {{.keys = At(kFilesKeys, 0), .hint = "Cursors, fonts and sky from the asset folder"},
                              {.keys = At(kFilesKeys, 1), .hint = "Replacement PNGs from the textures folder"},
                              {.keys = At(kFilesKeys, 2), .label = "Asset folder"},
                              {.keys = At(kFilesKeys, 3), .label = "Textures folder"}};

constexpr std::string_view kProxyKeys[] = {"network.use_system_proxy", "network.proxy", "network.proxy_scheme",
                                           "network.proxy_username", "network.proxy_password"};
constexpr Row kProxyRows[] = {
    {.keys = At(kProxyKeys, 0), .label = "System proxy", .hint = "Follow the desktop's proxy instead of a fixed one"},
    {.keys = At(kProxyKeys, 1), .label = "Fixed proxy", .hint = "host:port"},
    {.keys = At(kProxyKeys, 2), .label = "Type"},
    {.keys = At(kProxyKeys, 3), .label = "Username", .hint = "Leave empty if the proxy has no login"},
    {.keys = At(kProxyKeys, 4), .label = "Password"}};

constexpr std::string_view kCertificateKeys[] = {"network.ca_bundle"};
constexpr Row kCertificateRows[] = {{.keys = At(kCertificateKeys, 0), .label = "CA bundle", .hint = "The system's certificates"}};

constexpr std::string_view kFleasionKeys[] = {"integrations.fleasion.proxy_mode", "integrations.fleasion.proxy_port",
                                              "integrations.fleasion.ca_certificate",
                                              "integrations.fleasion.clear_cache_on_launch"};
constexpr Row kFleasionRows[] = {
    {.keys = At(kFleasionKeys, 0), .hint = "Match the mode set in Fleasion"},
    {.keys = At(kFleasionKeys, 1)},
    {.keys = At(kFleasionKeys, 2), .hint = "Fleasion's own, in ~/.config/Fleasion"},
    {.keys = At(kFleasionKeys, 3), .label = "Clear cache on launch",
     .hint = "Loads new replacements; Roblox downloads assets again"}};

constexpr std::string_view kPresenceKeys[] = {"integrations.discord_rpc.show_place_name",
                                              "integrations.discord_rpc.show_elapsed_time",
                                              "integrations.discord_rpc.application_id"};
constexpr Row kPresenceRows[] = {
    {.keys = At(kPresenceKeys, 0), .label = "Experience name", .hint = "Show the experience you're in"},
    {.keys = At(kPresenceKeys, 1), .label = "Elapsed time"},
    {.keys = At(kPresenceKeys, 2), .hint = "Empty uses Nightcap's own Discord app"}};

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

constexpr std::string_view kHeadsetKeys[] = {"vr.mode", "vr.runtime"};
constexpr Row kHeadsetRows[] = {{.keys = At(kHeadsetKeys, 0)}, {.keys = At(kHeadsetKeys, 1)}};
constexpr std::string_view kVrImageKeys[] = {"vr.render_scale", "vr.frame_rate_limit", "vr.srgb"};
constexpr Row kVrImageRows[] = {{.keys = At(kVrImageKeys, 0), .unit = "%"},
                                {.keys = At(kVrImageKeys, 1), .label = "Limit", .unit = "fps"},
                                {.keys = At(kVrImageKeys, 2)}};
constexpr std::string_view kVrBodyKeys[] = {"vr.hand_pose", "vr.hand_pitch", "vr.world_scale"};
constexpr Row kVrBodyRows[] = {{.keys = At(kVrBodyKeys, 0)},
                               {.keys = At(kVrBodyKeys, 1), .unit = "°"},
                               {.keys = At(kVrBodyKeys, 2), .unit = "%"}};
constexpr std::string_view kVrMenuKeys[] = {"vr.spatial_toolbar"};
constexpr Row kVrMenuRows[] = {{.keys = At(kVrMenuKeys, 0), .hint = "Off keeps the older bottom bar"}};

constexpr std::string_view kLauncherKeys[] = {"launcher.open_game_directly", "launcher.after_play",
                                             "launcher.server_history", "launcher.check_servers",
                                             "launcher.remove_closed_servers"};
constexpr Row kLauncherRows[] = {
    {.keys = At(kLauncherKeys, 0), .label = "Skip the launcher", .hint = "The app menu entry starts the game"},
    {.keys = At(kLauncherKeys, 1), .label = "After Play"},
    {.keys = At(kLauncherKeys, 2), .label = "Servers kept", .unit = "servers"},
    {.keys = At(kLauncherKeys, 3), .label = "Check servers", .hint = "Asks Roblox if they're still running"},
    {.keys = At(kLauncherKeys, 4), .label = "Remove closed", .hint = "Once a check finds one closed"}};
constexpr std::string_view kUpdateKeys[] = {"updates.automatic"};
constexpr Row kUpdateRows[] = {
    {.keys = At(kUpdateKeys, 0), .label = "Automatic updates", .hint = "Off keeps the Roblox build you have"}};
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
     {}, kPlain, "3D world"},
    {"anti_aliasing", "Anti-aliasing & sharpening", "Smooths and sharpens the 3D world; menus and text stay as they are",
     kSmoothRows, {}, kPlain, "3D world"},
    {"bloom", "Bloom", "The glow Roblox draws around bright and neon parts", kBloomRows, {}, kPlain, "3D world"}};
constexpr Group kGame[] = {
    {"window", "Window", "Size and look when the game opens", kWindowRows, {}, kPlain, "Display"},
    {"input", "Input", "Mouse, keyboard and controller", kInputRows, {}, kPlain, "Controls"},
    {"stats", "Performance overlay", "Frame rate and ping while you play", kStatsRows, {}, kPlain, "Overlays"},
    {"location", "Server location", "A popup at the top centre after joining", kLocationRows, "overlay.location",
     kPlain, "Overlays"},
    {"performance", "Performance", "System tuning while you play", kTuningRows, {}, kPlain, "Performance"},
    {"audio", "Audio", "The devices Roblox plays and records through", kAudioRows, {}, GroupKind::kAudio, "Audio"}};
constexpr Group kVisuals[] = {
    {"sky", "Sky", "Applies the next time Nightcap starts", kSkyRows, {}, GroupKind::kSky, "In game"},
    {"font", "Font", "One font for Roblox's menus and games", kFontRows, {}, GroupKind::kFont, "In game"},
    {"cursors", "Cursors", "Click one to pick a PNG. Applies the next time Nightcap starts", {}, {},
     GroupKind::kCursors, "In game"},
    {"files", "Custom files", "Your own assets and textures in place of Roblox's", kFilesRows, {}, kPlain,
     "Your files"}};
constexpr Group kSounds[] = {
    {"character_sounds", "Character", "OGG, MP3 or WAV. Applies the next time Nightcap starts", {}, {},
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
    {"images", "Images", "An image key from the Discord app, or {place_icon}", kImageRows, {},
     GroupKind::kTemplates}};
[[maybe_unused]] constexpr Group kVr[] = {
    {"headset", "Headset", "Applies the next time Nightcap starts", kHeadsetRows},
    {"vr_image", "Image", "What the headset shows, and how fast", kVrImageRows},
    {"vr_body", "Hands and scale", "How your movements reach the game", kVrBodyRows},
    {"vr_menus", "Menus", "Roblox's own VR menus", kVrMenuRows}};
constexpr Group kSystem[] = {
    {"launcher", "Launcher", "What the app menu entry opens, and the server list", kLauncherRows, {}, kPlain,
     "Launcher"},
    {"updates", "Updates", "Roblox stops old builds from joining after a while", kUpdateRows, {},
     GroupKind::kUpdates, "Account and updates"},
    {"sign_in", "Sign-in", "Turning the keyring off signs you out", kSignInRows, {}, kPlain, "Account and updates"},
    {"app_icon", "App icon", "What your app menu and taskbar show for Nightcap", {}, {}, GroupKind::kAppIcon,
     "Desktop"},
    {"runtime", "Runtime", "How Nightcap starts", kRuntimeRows, {}, kPlain, "Desktop"},
    {"storage", "Storage", "Downloaded game assets and Nightcap's own files", kStorageRows, {}, GroupKind::kStorage,
     "Files and logs"},
    {"logs", "Logs", "What Nightcap wrote the last time it ran", {}, {}, GroupKind::kLogs, "Files and logs"}};

constexpr Page kPages[] = {
    {"game", "Game", "How Roblox runs, what it shows on screen and its sound", "game", kGame, PageKind::kSettings,
     "Play"},
    {"graphics", "Graphics", "Frame rate and how the 3D world is drawn", "display", kGraphics, PageKind::kSettings,
     "Play"},
#ifdef NIGHTCAP_HAS_VR
    {"vr", "VR", "Play in an OpenXR headset", "headset", kVr, PageKind::kSettings, "Play"},
#endif
    {"visuals", "Visuals", "Sky, font, cursors and your own files", "look", kVisuals, PageKind::kSettings,
     "Personalize"},
    {"sounds", "Sounds", "Your own sounds in place of Roblox's", "sound", kSounds, PageKind::kSettings,
     "Personalize"},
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
