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

constexpr std::string_view kFrameKeys[] = {
    "graphics.frame_rate_limit", "studio.frame_rate_limit", "graphics.vsync", "graphics.present_mode"};
constexpr Row kFrameRows[] = {
    {.keys = At(kFrameKeys, 0), .label = "Limit", .unit = "fps", .side = Side::kPlayer},
    {.keys = At(kFrameKeys, 1), .label = "Limit", .unit = "fps", .side = Side::kStudio},
    {.keys = At(kFrameKeys, 3)},
    {.keys = At(kFrameKeys, 2)}};

constexpr std::string_view kWindowKeys[] = {"window.width", "window.height",         "window.high_dpi",
                                            "window.title", "window.close_on_leave", "runtime.headless"};
constexpr Row kWindowRows[] = {
    {.keys = At(kWindowKeys, 0, 2), .label = "Starting size", .joiner = "×"},
    {.keys = At(kWindowKeys, 3), .hint = "Roblox", .short_text = true},
    {.keys = At(kWindowKeys, 2), .hint = "Sharper, but slower"},
    {.keys = At(kWindowKeys, 4), .hint = "Teleports don't count"},
    {.keys = At(kWindowKeys, 5), .label = "No window", .hint = "For testing; the game can't be seen or played"}};

constexpr std::string_view kStudioWindowKeys[] = {"studio.mac_title_bar", "studio.title_buttons"};
constexpr Row kStudioWindowRows[] = {
    {.keys = At(kStudioWindowKeys, 0), .hint = "Close, minimize and zoom in the File menu's row"},
    {.keys = At(kStudioWindowKeys, 1)}};

constexpr std::string_view kThemeKeys[] = {"appearance.theme", "runtime.do_not_disturb"};
constexpr Row kThemeRows[] = {
    {.keys = At(kThemeKeys, 0)},
    {.keys = At(kThemeKeys, 1), .label = "Do not disturb", .hint = "Remove pre-game annoyances"}};

constexpr std::string_view kUpscaleKeys[] = {"graphics.upscaler", "graphics.render_scale"};
constexpr Row kUpscaleRows[] = {
    {.keys = At(kUpscaleKeys, 0)}, {.keys = At(kUpscaleKeys, 1), .label = "Render scale", .unit = "%"}};

constexpr std::string_view kSmoothKeys[] = {"graphics.anti_aliasing", "graphics.sharpness"};
constexpr Row kSmoothRows[] = {
    {.keys = At(kSmoothKeys, 0), .section = "Smoothing"},
    {.keys = At(kSmoothKeys, 1), .label = "Amount", .unit = "%", .section = "Sharpening"}};

constexpr std::string_view kBloomKeys[] = {"graphics.bloom", "graphics.bloom_threshold"};
constexpr Row kBloomRows[] = {
    {.keys = At(kBloomKeys, 0), .label = "Strength", .unit = "%", .zero_label = "Off"},
    {.keys = At(kBloomKeys, 1), .label = "Threshold", .unit = "%"}};

constexpr std::string_view kInputKeys[] = {"input.system_cursor", "input.controller_deadzone", "input.anti_afk"};
constexpr Row kInputRows[] = {
    {.keys = At(kInputKeys, 1), .hint = "For sticks that drift", .unit = "%", .zero_label = "Off"},
    {.keys = At(kInputKeys, 0), .hint = "Your desktop's arrow, hand and text cursors"},
    {.keys = At(kInputKeys, 2), .hint = "So Roblox doesn't kick you after 20 idle minutes"}};

constexpr std::string_view kTuningKeys[] = {
    "graphics.renderer", "performance.encode_thread", "performance.gamemode", "performance.cpu_cores",
    "performance.memory_limit_mb"};
constexpr Row kTuningRows[] = {
    {.keys = At(kTuningKeys, 0),
     .hint = "Applies the next time the game starts",
     .section = "Rendering",
     .studio_hint = "Applies the next time Studio starts"},
    {.keys = At(kTuningKeys, 1), .hint = "Automatic uses it with 4 or more CPU threads", .section = "Rendering"},
    {.keys = At(kTuningKeys, 2), .section = "System"},
    {.keys = At(kTuningKeys, 3),
     .hint = "Fastest cores first; applies the next time the game starts",
     .zero_label = "All",
     .section = "System",
     .studio_hint = "Fastest cores first; applies the next time Studio starts"},
    {.keys = At(kTuningKeys, 4), .unit = "MiB", .zero_label = "Off", .section = "System"}};

constexpr std::string_view kGpuKeys[] = {"graphics.gpu"};
constexpr Row kGpuRows[] = {{.keys = At(kGpuKeys, 0)}};

constexpr std::string_view kAudioKeys[] = {"audio.output_device", "audio.input_device"};
constexpr Row kAudioRows[] = {
    {.keys = At(kAudioKeys, 0), .label = "Output"}, {.keys = At(kAudioKeys, 1), .label = "Input"}};

constexpr std::string_view kFontKeys[] = {"font"};
constexpr Row kFontRows[] = {{.keys = At(kFontKeys, 0)}};

constexpr std::string_view kLocationKeys[] = {"overlay.location_flag", "overlay.location_offset"};
constexpr Row kLocationRows[] = {
    {.keys = At(kLocationKeys, 1), .hint = "12 lines it up with the top bar", .unit = "px"},
    {.keys = At(kLocationKeys, 0), .hint = "Instead of the country code"}};

constexpr std::string_view kStatsKeys[] = {
    "overlay.ping", "overlay.fps", "overlay.position", "overlay.update_interval_ms"};
constexpr Row kStatsRows[] = {
    {.keys = At(kStatsKeys, 0)},
    {.keys = At(kStatsKeys, 1)},
    {.keys = At(kStatsKeys, 2), .hint = "Choosing another one puts it back if you dragged it"},
    {.keys = At(kStatsKeys, 3)}};

constexpr std::string_view kPressKeys[] = {
    "overlay.keys_device", "overlay.keys_controller", "overlay.keys_style", "overlay.keys_preset",
    "overlay.keys_mouse"};
constexpr Row kPressRows[] = {
    {.keys = At(kPressKeys, 0), .hint = "Auto shows whichever you used last"},
    {.keys = At(kPressKeys, 1), .hint = "Pick one if Auto gets yours wrong"},
    {.keys = At(kPressKeys, 2)},
    {.keys = At(kPressKeys, 3),
     .hint = "Movement: WASD, Space. Action: + Q, E, Shift, Ctrl. Full: + 1 to 4, Tab, R, F"},
    {.keys = At(kPressKeys, 4), .hint = "Movement is a dot that goes the way you move the mouse"}};

constexpr std::string_view kMoveKeys[] = {"overlay.edit_key"};
constexpr Row kMoveRows[] = {{.keys = kMoveKeys, .hint = "Any key, or a middle or side mouse button"}};

constexpr std::string_view kFilesKeys[] = {
    "assets.overlay", "asset_folder", "assets.texture_overrides", "textures_folder"};
constexpr Row kFilesRows[] = {
    {.keys = At(kFilesKeys, 0), .hint = "Files from the asset folder in place of Roblox's", .section = "Assets"},
    {.keys = At(kFilesKeys, 1), .label = "Asset folder", .section = "Assets"},
    {.keys = At(kFilesKeys, 2), .hint = "Replacement PNGs from the textures folder", .section = "Textures"},
    {.keys = At(kFilesKeys, 3), .label = "Textures folder", .section = "Textures"}};

constexpr std::string_view kProxyKeys[] = {
    "network.use_system_proxy", "network.proxy", "network.proxy_scheme", "network.proxy_username",
    "network.proxy_password"};
constexpr Row kProxyRows[] = {
    {.keys = At(kProxyKeys, 0), .label = "System proxy", .hint = "Follow the desktop's proxy instead of a fixed one"},
    {.keys = At(kProxyKeys, 1), .label = "Address", .hint = "host:port", .section = "Fixed proxy"},
    {.keys = At(kProxyKeys, 2), .label = "Type", .section = "Fixed proxy"},
    {.keys = At(kProxyKeys, 3),
     .label = "Username",
     .hint = "Leave empty if the proxy has no login",
     .section = "Login"},
    {.keys = At(kProxyKeys, 4), .label = "Password", .section = "Login"}};

constexpr std::string_view kCertificateKeys[] = {"network.ca_bundle"};
constexpr Row kCertificateRows[] = {
    {.keys = At(kCertificateKeys, 0), .label = "CA bundle", .hint = "The system's certificates"}};

constexpr std::string_view kPresenceKeys[] = {
    "integrations.discord_rpc.show_place_name", "integrations.discord_rpc.show_elapsed_time",
    "integrations.discord_rpc.game_status", "integrations.discord_rpc.app", "integrations.discord_rpc.application_id"};
constexpr Row kPresenceRows[] = {
    {.keys = At(kPresenceKeys, 0),
     .label = "Experience name",
     .hint = "Show the experience you're in",
     .section = "Shown"},
    {.keys = At(kPresenceKeys, 1), .label = "Elapsed time", .section = "Shown"},
    {.keys = At(kPresenceKeys, 2), .label = "Game status", .hint = "Text and images a game sends", .section = "Shown"},
    {.keys = At(kPresenceKeys, 3), .hint = "Roblox shows as Roblox itself", .section = "Discord app"},
    {.keys = At(kPresenceKeys, 4), .label = "Own app ID", .hint = "Replaces the app above", .section = "Discord app"}};

constexpr std::string_view kJoinKeys[] = {
    "integrations.discord_rpc.join.public_servers_only", "integrations.discord_rpc.join.button_label"};
constexpr Row kJoinRows[] = {
    {.keys = At(kJoinKeys, 1), .label = "Label", .short_text = true},
    {.keys = At(kJoinKeys, 0), .label = "Public only", .hint = "Never share a private or reserved server"}};

constexpr std::string_view kTextKeys[] = {
    "integrations.discord_rpc.text.title",   "integrations.discord_rpc.text.playing",
    "integrations.discord_rpc.text.state",   "integrations.discord_rpc.text.browsing",
    "integrations.discord_rpc.text.joining", "integrations.discord_rpc.text.unknown_place"};
constexpr Row kTextRows[] = {{.keys = At(kTextKeys, 0)}, {.keys = At(kTextKeys, 1)}, {.keys = At(kTextKeys, 2)},
                             {.keys = At(kTextKeys, 3)}, {.keys = At(kTextKeys, 4)}, {.keys = At(kTextKeys, 5)}};

constexpr std::string_view kImageKeys[] = {
    "integrations.discord_rpc.images.large", "integrations.discord_rpc.images.large_text",
    "integrations.discord_rpc.images.small", "integrations.discord_rpc.images.small_text"};
constexpr Row kImageRows[] = {
    {.keys = At(kImageKeys, 0)}, {.keys = At(kImageKeys, 1)}, {.keys = At(kImageKeys, 2)}, {.keys = At(kImageKeys, 3)}};

constexpr std::string_view kLauncherKeys[] = {
    "launcher.open_game_directly", "launcher.after_play",       "launcher.server_history",    "launcher.check_servers",
    "launcher.play_time",          "launcher.system_title_bar", "launcher.corner_radius",     "launcher.window_opacity",
    "launcher.desktop_colors",     "launcher.text_size",        "launcher.reopen_after_game", "launcher.accent",
    "launcher.blur_desktop",
};
constexpr std::string_view kBackgroundKeys[] = {
    "launcher.background",      "launcher.background_file",  "launcher.background_fit", "launcher.background_dim",
    "launcher.background_blur", "launcher.background_scene", "launcher.renderer"};
constexpr Row kLauncherRows[] = {
    {.keys = At(kLauncherKeys, 1), .label = "After Play", .section = "Starting", .side = Side::kPlayer},
    {.keys = At(kLauncherKeys, 10),
     .label = "Reopen when the game closes",
     .hint = "Crashes included",
     .section = "Starting",
     .side = Side::kPlayer},
    {.keys = At(kLauncherKeys, 0),
     .label = "Skip the launcher",
     .hint = "The app menu entry starts the game",
     .section = "Starting",
     .studio_hint = "Nightcap's app menu entry starts Roblox, not Studio"},
    {.keys = At(kLauncherKeys, 2),
     .label = "Servers kept",
     .unit = "servers",
     .section = "Server list",
     .side = Side::kPlayer},
    {.keys = At(kLauncherKeys, 3),
     .label = "Check servers",
     .hint = "Asks Roblox before rejoining one",
     .section = "Server list",
     .side = Side::kPlayer},
    {.keys = At(kLauncherKeys, 4),
     .label = "Count play time",
     .hint = "Time in each game, on Servers",
     .section = "Server list",
     .side = Side::kPlayer}};
constexpr std::string_view kLaunchKeys[] = {"launch.wrapper", "launch.environment"};
constexpr Row kLaunchRows[] = {
    {.keys = At(kLaunchKeys, 0), .label = "Wrapper"}, {.keys = At(kLaunchKeys, 1), .label = "Variables"}};
constexpr Row kLauncherThemeRows[] = {
    {.keys = At(kLauncherKeys, 8), .label = "Desktop colors", .hint = "Your desktop's light or dark mode and accent"},
    {.keys = At(kLauncherKeys, 11), .label = "Accent"}};
constexpr Row kBackgroundRows[] = {
    {.keys = At(kBackgroundKeys, 0), .label = "Show"},
    {.keys = At(kBackgroundKeys, 5), .label = "Scene"},
    {.keys = At(kBackgroundKeys, 1), .label = "Picture"},
    {.keys = At(kBackgroundKeys, 2), .label = "Fit"},
    {.keys = At(kBackgroundKeys, 3), .label = "Dim", .unit = "%", .zero_label = "Off"},
    {.keys = At(kBackgroundKeys, 4), .label = "Blur", .unit = "px", .zero_label = "Off"},
    {.keys = At(kBackgroundKeys, 6), .label = "Rendering", .hint = "A scene reopens the launcher to switch"}};
constexpr Row kSurfaceRows[] = {
    {.keys = At(kLauncherKeys, 5),
     .label = "System title bar",
     .hint = "Your desktop's, in place of Nightcap's",
     .section = "Window"},
    {.keys = At(kLauncherKeys, 6), .label = "Corners", .unit = "px", .zero_label = "Square", .section = "Window"},
    {.keys = At(kLauncherKeys, 7), .label = "Opacity", .unit = "%", .section = "Window"},
    {.keys = At(kLauncherKeys, 12), .label = "Glass", .hint = "Blurs the desktop behind", .section = "Window"}};
constexpr Row kTextSizeRows[] = {{.keys = At(kLauncherKeys, 9), .label = "Text size", .unit = "%"}};
constexpr std::string_view kUpdateKeys[] = {"updates.automatic", "updates.nightcap_automatic"};
constexpr Row kUpdateRows[] = {
    {.keys = At(kUpdateKeys, 0), .label = "Update Roblox", .hint = "When the launcher opens; off waits for Download"},
    {.keys = At(kUpdateKeys, 1), .label = "Update Nightcap", .hint = "When the launcher opens; off waits for Update"}};
constexpr std::string_view kSignInKeys[] = {"auth.keyring"};
constexpr Row kSignInRows[] = {
    {.keys = At(kSignInKeys, 0), .label = "Keyring", .hint = "Keep the Roblox sign-in in your desktop keyring"}};
constexpr std::string_view kStorageKeys[] = {"roblox_cache", "config_folder"};
constexpr Row kStorageRows[] = {
    {.keys = At(kStorageKeys, 0), .label = "Roblox cache"}, {.keys = At(kStorageKeys, 1), .label = "Config folder"}};
constexpr std::string_view kAppMenuKeys[] = {"runtime.app_menu_entry"};
constexpr Row kAppMenuRows[] = {
    {.keys = At(kAppMenuKeys, 0),
     .label = "In the app menu",
     .hint = "This AppImage, and the links and files it opens",
     .appimage_only = true}};

constexpr auto kPlain = GroupKind::kSettings;

constexpr Group kGraphics[] = {
    {"frame_rate",
     "Frame rate",
     "Roblox setting leaves the cap to the in-game menu",
     kFrameRows,
     {},
     kPlain,
     "Frames",
     Side::kBoth,
     "The limit is Studio's own; VSync and present mode are shared with the game"},
    {"upscaling",
     "Upscaling",
     "Draws the 3D world smaller for speed and rebuilds it at full size",
     kUpscaleRows,
     {},
     kPlain,
     "Image quality",
     Side::kPlayer},
    {"anti_aliasing",
     "Edges and detail",
     "Smooths and sharpens the 3D world; menus and text stay as they are",
     kSmoothRows,
     {},
     kPlain,
     "Image quality",
     Side::kPlayer},
    {"bloom",
     "Bloom",
     "The glow Roblox draws around bright and neon parts",
     kBloomRows,
     {},
     kPlain,
     "Image quality",
     Side::kPlayer},
    {"gpu",
     "Graphics card",
     "For computers with more than one",
     kGpuRows,
     {},
     GroupKind::kGpu,
     "Performance",
     Side::kPlayer},
    {"performance",
     "Tuning",
     "How Nightcap and your system spend their time while you play",
     kTuningRows,
     {},
     kPlain,
     "Performance",
     Side::kBoth,
     "Shared with the game: a change here changes both"},
    {"studio_window",
     "Window",
     "Applies the next time Studio starts",
     kStudioWindowRows,
     {},
     kPlain,
     "Window",
     Side::kStudio}};
constexpr Group kGame[] = {
    {"window",
     "Window",
     "Size and sharpness when the game opens, and when it closes",
     kWindowRows,
     {},
     kPlain,
     "Display"},
    {"roblox_menus",
     "Roblox menus",
     "Light or dark menus in Roblox; System follows your desktop",
     kThemeRows,
     {},
     kPlain,
     "Display"},
    {"input", "Input", "Mouse, keyboard and controller", kInputRows, {}, kPlain, "Controls"},
    {"audio", "Audio devices", "What Roblox plays and records through", kAudioRows, {}, GroupKind::kAudio, "Sound"},
    {"launch",
     "Launch options",
     "What the game starts through and with. Applies the next time it starts",
     kLaunchRows,
     {},
     GroupKind::kLaunch,
     "Starting"}};
constexpr Group kOverlays[] = {
    {"move", "Edit in game", "Move, resize and switch overlays while you play", kMoveRows},
    {"stats", "Ping/FPS", "On screen while you play", kStatsRows},
    {"location", "Server location", "A popup after joining", kLocationRows, "overlay.location"},
    {"keys", "Keys and mouse", "What you press, or your controller, on screen for your clips", kPressRows,
     "overlay.keys"},
    {"mangohud", "MangoHud", "More detailed stats, on Vulkan. MangoHud must be installed", {}, "performance.mangohud"}};
constexpr Group kAppearance[] = {
    {"launcher_theme",
     "Theme",
     "One click sets the accent, background and surface; save your own to come back to",
     kLauncherThemeRows,
     {},
     GroupKind::kThemes},
    {"launcher_background",
     "Background",
     "A picture or scene under the launcher's own colors; it moves while the launcher is on screen",
     kBackgroundRows,
     {},
     GroupKind::kBackground},
    {"surface",
     "Surface",
     "The window's title bar, corners, see-through and glass",
     kSurfaceRows,
     {},
     GroupKind::kSurface},
    {"launcher_text", "Text", "The size of the launcher's text and controls", kTextSizeRows},
    {"app_icon", "App icon", "What your app menu and taskbar show for Nightcap", {}, {}, GroupKind::kAppIcon}};
constexpr Group kMods[] = {
    {"font",
     "Font",
     "One font for Roblox's menus and games. Applies the next time Nightcap starts",
     kFontRows,
     {},
     GroupKind::kFont},
    {"cursors",
     "Cursors",
     "Click one to pick a PNG. Applies the next time Nightcap starts",
     {},
     {},
     GroupKind::kCursors},
    {"character_sounds",
     "Character sounds",
     "OGG, MP3 or WAV. Applies the next time Nightcap starts",
     {},
     {},
     GroupKind::kSounds},
    {"files", "Custom files", "Your own assets and textures in place of Roblox's", kFilesRows}};
constexpr Group kNetwork[] = {
    {"proxy", "Proxy", "Route Roblox through an HTTP or SOCKS5 proxy", kProxyRows},
    {"certificates", "Certificates", "CAs Roblox trusts besides the system ones, as one PEM file", kCertificateRows}};
constexpr Group kDiscord[] = {
    {"presence", "Rich Presence", "Shows what you play. Never signs in to Discord or reads a token", kPresenceRows,
     "integrations.discord_rpc.enabled", GroupKind::kPresence},
    {"join", "Join button", "Lets friends open the experience you're in", kJoinRows,
     "integrations.discord_rpc.join.enabled"},
    {"text", "Text", "A line whose value is missing is left out", kTextRows, {}, GroupKind::kTemplates},
    {"images",
     "Images",
     "An https URL, {place_icon}, or an image key from Nightcap's or your own app",
     kImageRows,
     {},
     GroupKind::kTemplates}};
constexpr Group kLauncher[] = {
    {"launcher",
     "Launcher",
     "What the app menu entry opens, and the server list",
     kLauncherRows,
     {},
     kPlain,
     {},
     Side::kBoth,
     "What the app menu entry opens"},
    {"links",
     "Links, files and app menu",
     "What Nightcap opens from your browser, file manager and app menu",
     kAppMenuRows,
     {},
     GroupKind::kLinks}};
constexpr Group kSystem[] = {
    {"updates",
     "Updates",
     "Roblox stops old builds from joining after a while",
     kUpdateRows,
     {},
     GroupKind::kUpdates,
     "Account and updates"},
    {"sign_in", "Sign-in", "Where the Roblox sign-in is kept", kSignInRows, {}, kPlain, "Account and updates"},
    {"storage",
     "Storage",
     "Downloaded game assets and Nightcap's own files",
     kStorageRows,
     {},
     GroupKind::kStorage,
     "Files and logs"},
    {"logs", "Logs", "What Nightcap wrote the last time it ran", {}, {}, GroupKind::kLogs, "Files and logs"}};

constexpr Page kPages[] = {
    {"game", "Game", "The window, your controls and sound", "game", kGame, PageKind::kSettings, "Roblox"},
    {"overlays", "Overlays", "What shows over the game while you play", "layers", kOverlays, PageKind::kSettings,
     "Roblox"},
    {"graphics", "Graphics", "Frame rate, image quality and performance", "display", kGraphics, PageKind::kSettings,
     "Roblox", "Roblox Studio", "Frame rate, performance and the window"},
    {"mods", "Mods", "Your own font, cursors, sounds and files in place of Roblox's", "mods", kMods,
     PageKind::kSettings, "Roblox"},
    {"fflags", "FFlags", "The flags Roblox starts with", "flag", {}, PageKind::kFlags, "Roblox"},
    {"network", "Network", "How Roblox reaches the internet", "network", kNetwork, PageKind::kSettings, "Online"},
    {"discord", "Discord", "What Discord shows while you play", "discord", kDiscord, PageKind::kSettings, "Online"},
    {"appearance", "Appearance", "How the launcher and its icon look", "look", kAppearance, PageKind::kSettings,
     "Nightcap"},
    {"launcher", "Launcher", "How Nightcap starts, and what opens with it", "launcher", kLauncher, PageKind::kSettings,
     "Nightcap"},
    {"system", "System", "Updates, sign-in, storage and logs", "system", kSystem, PageKind::kSettings, "Nightcap"},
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
