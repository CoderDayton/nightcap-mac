// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_CONFIG_SETTINGS_H_
#define NIGHTCAP_CONFIG_SETTINGS_H_

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "nightcap/network/proxy.h"

namespace nightcap::config {

enum class Theme { kRoblox, kSystem, kLight, kDark };
enum class Vsync { kOn, kOff };
enum class PresentMode { kAuto, kFifo, kMailbox, kImmediate };
enum class Upscaler { kOff, kSgsr2, kFsr3 };
enum class AntiAliasing { kOff, kTaa, kSmaa };
enum class GameMode { kAuto, kOff };
enum class EncodeThread { kAuto, kOn, kOff };
enum class Renderer { kAuto, kMetal, kOpenGl };
enum class OverlayPosition { kTopCenter, kTopRight, kBottomLeft, kBottomCenter, kBottomRight };
enum class KeysStyle { kKeycaps, kOutline, kPill };
enum class KeysPreset { kMovement, kAction, kFull };
enum class KeysMouse { kOff, kClicks, kMovement };
enum class KeysDevice { kAuto, kKeys, kController };
enum class KeysController { kAuto, kXbox, kPlayStation };
enum class VrMode { kOff, kOn, kAuto };
enum class VrHandPose { kAim, kGrip };
enum class VrSrgb { kAuto, kOn, kOff };
enum class TitleButtons { kLeft, kRight };
enum class AfterPlay { kKeep, kMinimize, kClose };
enum class DiscordApp { kNightcap, kRoblox };

// graphics.frame_rate_limit: -1 leaves the cap to Roblox's own settings.
struct FrameRateLimit {
    enum class Mode { kUnmanaged, kDisplay, kFixed, kUnlimited, kVrr };
    Mode mode = Mode::kUnmanaged;
    int fixed_fps = 0;

    friend bool operator==(const FrameRateLimit&, const FrameRateLimit&) = default;
};

inline constexpr int kMaximumOverlayLocationOffset = 200;
inline constexpr int kMaximumControllerDeadzone = 50;

struct RuntimeSettings {
    bool headless = false;
    bool app_menu_entry = false;
    bool do_not_disturb = false;
};

// launcher.server_history: how many past servers the launcher keeps; 0 keeps none.
inline constexpr int kMinimumServerHistory = 0;
inline constexpr int kMaximumServerHistory = 100;
// launcher.corner_radius in pixels, launcher.window_opacity in percent. The launcher keeps the window at least half
// solid unless Glass is on.
inline constexpr int kMaximumCornerRadius = 20;
inline constexpr int kMinimumWindowOpacity = 20;
// launcher.text_size in percent, on top of the size the launcher picks for the screen.
inline constexpr int kMinimumTextSize = 80;
inline constexpr int kMaximumTextSize = 160;
// launcher.background_dim: how solid the launcher's own background is over the picture, in percent; background_blur
// in pixels.
inline constexpr int kMaximumBackgroundDim = 95;
inline constexpr int kMaximumBackgroundBlur = 40;

enum class LauncherBackground { kNone, kPicture, kScene };
enum class BackgroundFit { kFill, kFit };
enum class LauncherScene {
    kMoonrise,
    kAbyss,
    kHanami,
    kSuminagashi,
    kRain,
    kFireflies,
    kAurora,
    kStarlight,
    kSkyline,
    kLanterns
};
// How the launcher draws: Automatic is the CPU unless something on screen needs the GPU.
enum class LauncherRenderer { kAuto, kGpu, kCpu };

struct LauncherSettings {
    bool open_game_directly = false;
    AfterPlay after_play = AfterPlay::kKeep;
    bool reopen_after_game = false;
    int server_history = 20;
    bool check_servers = true;
    bool play_time = true;
    bool system_title_bar = false;
    int corner_radius = 7;
    int window_opacity = 100;
    int text_size = 100;
    bool desktop_colors = false;
    // launcher.accent: "#rrggbb" in lower case over the palette's accent; empty keeps the palette's.
    std::string accent;
    LauncherBackground background = LauncherBackground::kNone;
    // A still or animated picture: PNG, JPEG, WebP or GIF.
    std::optional<std::filesystem::path> background_file;
    BackgroundFit background_fit = BackgroundFit::kFill;
    int background_dim = 70;
    int background_blur = 0;
    LauncherScene background_scene = LauncherScene::kMoonrise;
    // Shown as Glass: asks the compositor to blur what shows through the window below full opacity.
    bool blur_desktop = false;
    LauncherRenderer renderer = LauncherRenderer::kAuto;
};

// Scenes are shaders, so a scene background needs the GPU renderer; everything else draws on the CPU.
inline bool LauncherUsesGpu(const LauncherSettings& launcher) {
    if (launcher.renderer != LauncherRenderer::kAuto) return launcher.renderer == LauncherRenderer::kGpu;
    return launcher.background == LauncherBackground::kScene;
}

struct AuthSettings {
    bool keyring = false;
};

struct AppearanceSettings {
    Theme theme = Theme::kRoblox;
};

struct GraphicsSettings {
    FrameRateLimit frame_rate_limit;
    Vsync vsync = Vsync::kOff;
    PresentMode present_mode = PresentMode::kAuto;
    Upscaler upscaler = Upscaler::kOff;
    // With an upscaler: percent of the window's width and height the 3D world is drawn at.
    int render_scale = 67;
    // Percent of SA-RCAS's full sharpening; 0 is off. See EffectiveSharpness.
    int sharpness = 0;
    // Anti-aliasing of the 3D world at full size, with upscaler off.
    AntiAliasing anti_aliasing = AntiAliasing::kOff;
    // Percent of the bloom intensity each game sets.
    int bloom = 100;
    // Percent of white a part must pass to glow; 0 keeps each game's own threshold.
    int bloom_threshold = 0;
    // "<name>@<id>" or a name naming the Vulkan device, or "auto" for discrete before integrated.
    std::string gpu = "auto";
    Renderer renderer = Renderer::kAuto;
};

// The NIGHTCAP_METAL value a renderer choice sets; automatic sets none, leaving Metal unless the
// client's FFlags prefer OpenGL.
inline std::optional<std::string_view> MetalVariable(Renderer renderer) {
    if (renderer == Renderer::kMetal) return "1";
    if (renderer == Renderer::kOpenGl) return "0";
    return std::nullopt;
}

// The least sharpness that is on, and where it starts when an upscaler or
// anti-aliasing keeps it on.
inline constexpr int kMinimumSharpness = 20;
inline constexpr int kKeptSharpness = 80;

inline int EffectiveSharpness(const GraphicsSettings& graphics) {
    if (graphics.sharpness > 0) return graphics.sharpness < kMinimumSharpness ? kMinimumSharpness : graphics.sharpness;
    const bool kept = graphics.upscaler != Upscaler::kOff || graphics.anti_aliasing != AntiAliasing::kOff;
    return kept ? kKeptSharpness : 0;
}

struct AssetSettings {
    bool overlay = true;
    bool texture_overrides = true;
};

struct PerformanceSettings {
    std::int64_t memory_limit_mb = 0;
    GameMode gamemode = GameMode::kAuto;
    bool mangohud = false;
    EncodeThread encode_thread = EncodeThread::kAuto;
    // CPU threads the game may run on, fastest first; 0 is all of them.
    std::int64_t cpu_cores = 0;
};

inline constexpr std::int64_t kMaximumCpuCores = 1024;

struct AudioSettings {
    std::string output_device = "default";
    std::string input_device = "default";

    bool microphone_enabled() const { return input_device != "disabled"; }
};

struct InputSettings {
    bool system_cursor = false;
    int controller_deadzone = 0;  // percent of stick travel
    bool anti_afk = false;
};

struct OverlaySettings {
    bool location = false;
    bool location_flag = false;
    int location_offset = 12;
    bool fps = false;
    bool ping = false;
    OverlayPosition position = OverlayPosition::kBottomLeft;
    // How often the frame rate and ping readouts change, in milliseconds.
    int update_interval_ms = 500;
    // The SDL scancode that opens edit mode, F8. 0 is none.
    int edit_key = 65;
    bool keys = false;
    KeysStyle keys_style = KeysStyle::kKeycaps;
    KeysPreset keys_preset = KeysPreset::kAction;
    KeysMouse keys_mouse = KeysMouse::kMovement;
    KeysDevice keys_device = KeysDevice::kAuto;
    KeysController keys_controller = KeysController::kAuto;
};

struct WindowSettings {
    int width = 1280;
    int height = 720;
    std::string title = "Roblox";
    bool high_dpi = false;
    bool close_on_leave = false;
};

struct NetworkSettings {
    bool use_system_proxy = false;
    std::optional<std::string> proxy_host;
    std::optional<std::string> proxy_port;
    std::optional<std::string> proxy_scheme;
    std::optional<std::string> proxy_username;
    std::optional<std::string> proxy_password;
    std::optional<std::filesystem::path> ca_bundle;
};

// Text and image fields expand {place_name}, {place_icon} and {creator_name};
// a field that expands an empty placeholder, or renders empty, is left out.
struct DiscordRpcSettings {
    bool enabled = true;
    bool show_place_name = true;
    bool show_elapsed_time = true;
    // Lets a game set its own text and images through "[BloxstrapRPC]" log lines.
    bool game_status = true;
    DiscordApp app = DiscordApp::kNightcap;
    bool join_enabled = true;
    bool public_servers_only = true;
    std::string join_button_label = "Join Server";
    // An app of your own; replaces `app` when set.
    std::string application_id;
    struct {
        std::string title = "Roblox";
        std::string browsing = "Idle";
        std::string joining = "Joining an experience";
        std::string playing = "Playing {place_name}";
        std::string state = "by {creator_name}";
        std::string unknown_place = "Unknown experience";
    } text;
    // An https URL or a Discord application asset key; the small image shows
    // only beside a large one. Roblox's app has no asset keys, so only URLs show there.
    struct {
        std::string large = "{place_icon}";
        std::string large_text = "{place_name}";
        std::string small = "roblox_small";
        std::string small_text = "Roblox";
    } images;
};

// vr.runtime: "auto", "steamvr", "monado", "wivrn" or an absolute path to a
// runtime manifest. Scales are percentages.
struct VrSettings {
    VrMode mode = VrMode::kOff;
    std::string runtime = "auto";
    int render_scale = 100;
    FrameRateLimit frame_rate_limit;
    VrHandPose hand_pose = VrHandPose::kAim;
    int hand_pitch = 0;
    int world_scale = 100;
    VrSrgb srgb = VrSrgb::kAuto;
    bool spatial_toolbar = true;
};

// What only a Studio launch reads.
struct StudioSettings {
    FrameRateLimit frame_rate_limit;
    bool mac_title_bar = false;
    TitleButtons title_buttons = TitleButtons::kLeft;
};

// launch.wrapper is a command line; launch.environment holds NAME=value lines (runtime/launch_options.h).
struct LaunchSettings {
    std::string wrapper;
    std::optional<std::string> environment;
};

struct Settings {
    Settings();

    RuntimeSettings runtime;
    LauncherSettings launcher;
    LaunchSettings launch;
    AuthSettings auth;
    AppearanceSettings appearance;
    GraphicsSettings graphics;
    AssetSettings assets;
    PerformanceSettings performance;
    AudioSettings audio;
    InputSettings input;
    OverlaySettings overlay;
    WindowSettings window;
    NetworkSettings network;
    DiscordRpcSettings discord_rpc;
    VrSettings vr;
    StudioSettings studio;
};

inline constexpr std::string_view kRobloxDiscordApplicationId = "363445589247131668";

// The Discord app presence speaks as. A saved copy of the bundled ID counts as no own app.
std::string DiscordApplicationId(const DiscordRpcSettings& discord);
// Equal in all that presence shows: everything but the app and the on/off switch.
bool SameDiscordDisplay(const DiscordRpcSettings& a, const DiscordRpcSettings& b);
// A key the running game takes from config.yaml without a restart.
bool GameFollowsLive(std::string_view key);

std::optional<network::Proxy> FixedProxy(const NetworkSettings& network);
std::optional<network::Proxy> EffectiveProxy(const Settings& settings);

std::optional<FrameRateLimit> ParseFrameRateLimit(std::string_view value);
std::string FrameRateLimitName(const FrameRateLimit& limit);

}  // namespace nightcap::config

#endif  // NIGHTCAP_CONFIG_SETTINGS_H_
