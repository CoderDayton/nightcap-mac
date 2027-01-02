// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <vector>

#include "nightcap/config/key_table.h"
#include "nightcap/config/settings.h"
#include "nightcap/settings/schema.h"

namespace nightcap::settings {
namespace {

constexpr Choice kFrameRates[] = {
    {"", "Roblox"}, {"display", "Display"}, {"unlimited", "Unlimited"}, {"vrr", "VRR"}, {"custom", "Custom"}};
constexpr Choice kStudioFrameRates[] = {
    {"", "Automatic"}, {"display", "Display"}, {"unlimited", "Unlimited"}, {"custom", "Custom"}};
constexpr Choice kVsync[] = {{"on", "On"}, {"off", "Off"}};
constexpr Alias kVsyncAliases[] = {{"auto", "off"}};
constexpr Choice kPresentModes[] = {{"", "Auto"}, {"fifo", "FIFO"}, {"mailbox", "Mailbox"}, {"immediate", "Immediate"}};
constexpr Alias kPresentModeAliases[] = {{"auto", ""}};
constexpr Choice kUpscalers[] = {{"", "Off"}, {"sgsr2", "SGSR 2"}, {"fsr3", "FSR 3.1"}};
constexpr Alias kUpscalerAliases[] = {{"off", ""}};
constexpr Check kNeedsUpscaler[] = {
    {"graphics.upscaler", Test::kEqual, "sgsr2"}, {"graphics.upscaler", Test::kEqual, "fsr3"}};
constexpr Check kKeepsSharpening[] = {
    {"graphics.upscaler", Test::kEqual, "sgsr2"},
    {"graphics.upscaler", Test::kEqual, "fsr3"},
    {"graphics.anti_aliasing", Test::kEqual, "taa"},
    {"graphics.anti_aliasing", Test::kEqual, "smaa"}};
constexpr Check kNoUpscaler[] = {{"graphics.upscaler", Test::kEqual, ""}};
constexpr Check kOwnTitleBar[] = {{"launcher.system_title_bar", Test::kOff, ""}};
constexpr Check kLeavesAfterPlay[] = {{"launcher.after_play", Test::kNotEqual, "keep"}};
constexpr Check kShowsPicture[] = {{"launcher.background", Test::kEqual, "picture"}};
constexpr Check kShowsBackground[] = {
    {"launcher.background", Test::kEqual, "picture"}, {"launcher.background", Test::kEqual, "scene"}};
constexpr Check kShowsScene[] = {{"launcher.background", Test::kEqual, "scene"}};
constexpr Choice kBackgrounds[] = {{"none", "None"}, {"picture", "Picture"}, {"scene", "Scene"}};
constexpr Choice kScenes[] = {{"moonrise", "Moonrise"},       {"abyss", "Abyss"},         {"hanami", "Hanami"},
                              {"suminagashi", "Suminagashi"}, {"rain", "Rain on glass"},  {"fireflies", "Fireflies"},
                              {"aurora", "Aurora"},           {"starlight", "Starlight"}, {"skyline", "Night city"},
                              {"lanterns", "Lanterns"}};
constexpr Choice kLauncherRenderers[] = {{"auto", "Automatic"}, {"gpu", "GPU"}, {"cpu", "CPU"}};
constexpr Choice kBackgroundFits[] = {{"fill", "Fill"}, {"fit", "Fit"}};
constexpr Choice kAntiAliasings[] = {{"", "Off"}, {"smaa", "SMAA"}, {"taa", "TAA"}};
// FSR 2's quality modes: 1.3×, 1.5×, 1.7× and 2× per axis.
constexpr Choice kRenderScales[] = {
    {"77", "Ultra quality (77%)"},
    {"67", "Quality (67%)"},
    {"59", "Balanced (59%)"},
    {"50", "Performance (50%)"},
    {kCustomChoice, "Custom"}};
constexpr Choice kSharpnesses[] = {
    {"0", "Off"}, {"50", "Soft (50%)"}, {"80", "Standard (80%)"}, {"100", "Strong (100%)"}, {kCustomChoice, "Custom"}};
constexpr Choice kBloomStrengths[] = {
    {"0", "Off"}, {"50", "Half (50%)"}, {"100", "As the game sets it"}, {kCustomChoice, "Custom"}};
constexpr Choice kBloomThresholds[] = {
    {"0", "As the game sets it"},
    {"100", "White and up (100%)"},
    {"150", "Brightest only (150%)"},
    {kCustomChoice, "Custom"}};
constexpr Choice kThemes[] = {{"system", "System"}, {"light", "Light"}, {"dark", "Dark"}};
constexpr Alias kThemeAliases[] = {{"roblox", "system"}};
constexpr Choice kPositions[] = {
    {"top_center", "Top center"},
    {"top_right", "Top right"},
    {"bottom_left", "Bottom left"},
    {"bottom_center", "Bottom center"},
    {"bottom_right", "Bottom right"}};
constexpr Choice kUpdateIntervals[] = {
    {"250", "0.25 s"}, {"500", "0.5 s"}, {"1000", "1 s"}, {"2000", "2 s"}, {"4000", "4 s"}};
constexpr Choice kKeysStyles[] = {{"keycaps", "Keycaps"}, {"outline", "Outline"}, {"pill", "Pill"}};
constexpr Choice kKeysPresets[] = {{"movement", "Movement"}, {"action", "Action"}, {"full", "Full"}};
constexpr Choice kKeysDevices[] = {{"auto", "Auto"}, {"keys", "Keys and mouse"}, {"controller", "Controller"}};
constexpr Choice kKeysControllers[] = {{"auto", "Auto"}, {"xbox", "Xbox"}, {"playstation", "PlayStation"}};
constexpr Choice kKeysMice[] = {{"off", "Off"}, {"clicks", "Clicks"}, {"movement", "Clicks and movement"}};
constexpr Choice kGameMode[] = {{"auto", "Automatic"}, {"off", "Off"}};
constexpr Choice kEncodeThread[] = {{"auto", "Automatic"}, {"on", "On"}, {"off", "Off"}};
constexpr Choice kRenderers[] = {{"auto", "Automatic"}, {"metal", "Metal (Vulkan)"}, {"opengl", "OpenGL"}};
constexpr Choice kOutputDevices[] = {{"default", "System default"}};
constexpr Choice kInputDevices[] = {{"default", "System default"}, {"disabled", "Off"}};
constexpr Choice kGpus[] = {{"auto", "Automatic"}};
constexpr Choice kSchemes[] = {{"http", "HTTP"}, {"socks5", "SOCKS5"}};
constexpr Alias kSchemeAliases[] = {{"https", "http"}, {"socks", "socks5"}, {"socks5h", "socks5"}};
constexpr Choice kVrModes[] = {{"off", "Off"}, {"on", "On"}, {"auto", "When a headset is on"}};
constexpr Choice kVrFrameRates[] = {{"", "Headset"}, {"custom", "Custom"}};
constexpr Choice kVrRuntimes[] = {
    {"auto", "Automatic"},
    {"steamvr", "SteamVR"},
    {"monado", "Monado"},
    {"wivrn", "WiVRn"},
    {kCustomChoice, "Custom manifest…"}};
constexpr Choice kVrHandPoses[] = {{"aim", "Pointing"}, {"grip", "Grip"}};
constexpr Choice kTitleButtons[] = {{"left", "Left"}, {"right", "Right"}};
constexpr Check kMacTitleBar[] = {{"studio.mac_title_bar", Test::kOn, ""}};
constexpr Choice kVrSrgb[] = {{"auto", "Automatic"}, {"on", "On"}, {"off", "Off"}};
constexpr Choice kAfterPlay[] = {{"keep", "Stay open"}, {"minimize", "Minimize to tray"}, {"close", "Close"}};
constexpr Choice kDiscordApps[] = {{"nightcap", "Nightcap"}, {"roblox", "Roblox"}};

constexpr std::string_view kProxyParts[] = {"network.proxy_host", "network.proxy_port"};
constexpr std::string_view kProxyClears[] = {
    "network.proxy_host", "network.proxy_port", "network.proxy_scheme", "network.proxy_username",
    "network.proxy_password"};
constexpr std::string_view kLoginClears[] = {"network.proxy_username", "network.proxy_password"};

constexpr Check kPresentModeAuto[] = {{"graphics.present_mode", Test::kEqual, ""}};
constexpr Check kNoVrrLimit[] = {{"graphics.frame_rate_limit", Test::kNotEqual, "vrr"}};
constexpr Check kNeedsLocation[] = {{"overlay.location", Test::kOn, {}}};
constexpr Check kNeedsKeys[] = {{"overlay.keys", Test::kOn, {}}};
constexpr Check kNeedsAStat[] = {{"overlay.fps", Test::kOn, {}}, {"overlay.ping", Test::kOn, {}}};
constexpr Check kFixedProxyEditable[] = {
    {"network.proxy", Test::kSet, {}}, {"network.use_system_proxy", Test::kOff, {}}};
constexpr Check kNeedsProxyHost[] = {{"network.proxy_host", Test::kSet, {}}};
constexpr Check kNeedsUsername[] = {{"network.proxy_username", Test::kSet, {}}};
constexpr Check kNeedsPlaceName[] = {{"integrations.discord_rpc.show_place_name", Test::kOn, {}}};

Setting Toggle(std::string_view key, std::string_view label, std::string_view help = {}) {
    return {.key = key, .control = Control::kToggle, .label = label, .help = help};
}
Setting Pick(std::string_view key, std::string_view label, std::string_view help, std::span<const Choice> choices,
             std::span<const Alias> aliases = {}) {
    return {
        .key = key, .control = Control::kChoice, .label = label, .help = help, .choices = choices, .aliases = aliases};
}
Setting Number(std::string_view key, std::string_view label, std::string_view help, std::int64_t step = 1) {
    return {.key = key, .control = Control::kNumber, .label = label, .help = help, .step = step};
}
Setting Text(std::string_view key, std::string_view label, std::string_view help = {}) {
    return {.key = key, .control = Control::kText, .label = label, .help = help};
}
Setting Act(std::string_view key, Action action, std::string_view label, std::string_view help = {}) {
    return {.key = key, .control = Control::kAction, .label = label, .help = help, .action = action};
}
Setting Tip(Setting setting, std::string_view tip) {
    setting.tip = tip;
    return setting;
}

std::vector<Setting> Rows() {
    std::vector<Setting> rows = {
        {.key = "graphics.frame_rate_limit",
         .control = Control::kFrameRate,
         .label = "Frame rate limit",
         .help = "Roblox setting leaves the cap to the in-game menu.",
         .tip = "How many frames the game may draw each second.\n"
                "• Roblox: use the cap in Roblox's own menu\n"
                "• Display: match your screen's refresh rate\n"
                "• Unlimited: no cap; uses the most power\n"
                "• VRR: just under your screen's refresh rate; play fullscreen with adaptive sync on\n"
                "• Custom: your own number",
         .choices = kFrameRates},
        {.key = "graphics.vsync",
         .control = Control::kChoice,
         .label = "VSync",
         .help = "Lines frames up with the display to stop tearing.",
         .tip = "Waits for your screen before showing each frame.\n"
                "• On: no tearing, a little more input delay\n"
                "• Off: least delay, but the picture can tear\n"
                "Only used while Present mode is Auto.",
         .choices = kVsync,
         .aliases = kVsyncAliases,
         .active_when_any = kPresentModeAuto,
         .active_when_all = kNoVrrLimit,
         .inactive_reason = "Present mode decides"},
        {.key = "graphics.present_mode",
         .control = Control::kChoice,
         .label = "Present mode",
         .help = "How frames reach the screen. Auto follows VSync; FIFO waits for the display; Mailbox shows the "
                 "newest frame without tearing; Immediate shows frames at once and can tear.",
         .tip = "How finished frames reach your screen. Auto suits most people.\n"
                "• FIFO: the same as VSync on\n"
                "• Mailbox: no tearing, low delay\n"
                "• Immediate: least delay, but the picture can tear",
         .choices = kPresentModes,
         .aliases = kPresentModeAliases,
         .active_when_all = kNoVrrLimit,
         .inactive_reason = "VRR uses FIFO"},
        {.key = "studio.frame_rate_limit",
         .control = Control::kFrameRate,
         .label = "Frame rate limit",
         .help = "Studio's own cap. Applies the next time Studio starts.",
         .tip = "How many frames Studio may draw each second.\n"
                "• Automatic: your screen's refresh rate, unless Studio holds a cap\n"
                "• Display: match your screen's refresh rate\n"
                "• Unlimited: no cap; uses the most power\n"
                "• Custom: your own number",
         .choices = kStudioFrameRates},
        Toggle(
            "studio.mac_title_bar", "Mac title bar",
            "Hides the desktop's window frame and puts a Mac's close, minimize and zoom buttons in Studio's File menu "
            "row. Applies the next time Studio starts."),
        {.key = "studio.title_buttons",
         .control = Control::kChoice,
         .label = "Button side",
         .help = "Left as on a Mac, or right with close in the corner. Applies the next time Studio starts.",
         .choices = kTitleButtons,
         .active_when_all = kMacTitleBar,
         .inactive_reason = "Needs the Mac title bar"},
        {.key = "graphics.anti_aliasing",
         .control = Control::kChoice,
         .label = "Anti-aliasing",
         .help = "Smooths the 3D world's jagged edges at full size. SMAA works on the current frame; TAA blends "
                 "earlier frames.",
         .tip = "Smooths jagged, stair-stepped edges.\n"
                "SMAA finds edges in each frame and blends along them.\n"
                "TAA blends recent frames, which softens the picture a little.\n"
                "Set Sharpening to 50–80% to bring the detail back.",
         .choices = kAntiAliasings,
         .aliases = kUpscalerAliases,
         .active_when_any = kNoUpscaler,
         .inactive_reason = "The upscaler anti-aliases"},
        {.key = "graphics.upscaler",
         .control = Control::kChoice,
         .label = "Upscaler",
         .help = "Draws the 3D world smaller and upscales it to the window. SGSR 2 and FSR 3.1 rebuild detail from "
                 "earlier frames; FSR 3.1 is sharper and steadier, and costs more GPU time. Menus and text stay sharp.",
         .tip = "Draws the 3D world smaller, then rebuilds it at full size, for more frames.\n"
                "• SGSR 2: the biggest frame rate gain\n"
                "• FSR 3.1: steadier fine detail, but slower; only gains\n"
                "  frames at low render scales\n"
                "Menus and text always stay sharp.",
         .choices = kUpscalers,
         .aliases = kUpscalerAliases},
        {.key = "graphics.render_scale",
         .control = Control::kSlider,
         .label = "3D render scale",
         .help = "The share of the window's size the 3D world is drawn at before it is upscaled. Lower is faster.",
         .tip = "How big the 3D world is drawn before it's upscaled.\n"
                "Start at Quality (67%). Lower gives more frames and a softer picture.\n"
                "If your frame rate doesn't change, your CPU is the limit\n"
                "and a lower scale won't help.",
         .choices = kRenderScales,
         .active_when_any = kNeedsUpscaler,
         .inactive_reason = "Needs an upscaler"},
        {.key = "graphics.sharpness",
         .control = Control::kSlider,
         .label = "Sharpening",
         .help = "How much the 3D world is sharpened, with SA-RCAS. Higher brings back more edge detail, and too "
                 "high can outline edges. An upscaler or anti-aliasing keeps it on.",
         .tip = "Brings back detail that upscaling or anti-aliasing softens.\n"
                "• With an upscaler: 80%\n"
                "• With TAA: 50–80%\n"
                "Too high draws outlines around edges. Every amount runs\n"
                "equally fast.",
         .choices = kSharpnesses,
         .floor = config::kMinimumSharpness,
         .required_when_any = kKeepsSharpening,
         .required_value = config::kKeptSharpness},
        {.key = "graphics.bloom",
         .control = Control::kSlider,
         .label = "Bloom strength",
         .help = "How strong the glow around bright and neon parts is, as a share of what each game sets.",
         .tip = "Some games set their glow so high that bright parts turn white.\n"
                "Lower it to see them again; 0% turns bloom off.\n"
                "The glow keeps its size, and every amount runs equally fast.\n"
                "Applies the next time Nightcap starts.",
         .choices = kBloomStrengths},
        {.key = "graphics.gpu",
         .control = Control::kDevice,
         .label = "GPU",
         .help = "Automatic picks a dedicated graphics card over one built into the CPU. Applies the next time "
                 "Nightcap starts.",
         .choices = kGpus},
        {.key = "graphics.bloom_threshold",
         .control = Control::kSlider,
         .label = "Bloom threshold",
         .help = "How bright a part must be to glow, as a percentage of white. 0 keeps the game's own threshold.",
         .tip = "Stops pale floors, snow and walls from glowing while neon\n"
                "and lights still do.\n"
                "• 100%: only white and brighter glows\n"
                "• 150%: only the brightest lights glow\n"
                "A game whose own threshold is higher keeps it.\n"
                "Applies the next time Nightcap starts.",
         .choices = kBloomThresholds},
        Tip(Toggle("window.high_dpi", "High-DPI rendering",
                   "Render at the display's full pixel density. Sharper, but slower."),
            "For screens with display scaling, such as 4K at 200%.\n"
            "Draws at the screen's real resolution: sharper, but the GPU\n"
            "draws many more pixels."),
        Pick("appearance.theme", "Theme", "Roblox's theme. Matches the in-game setting; System follows your desktop.",
             kThemes, kThemeAliases),
        {.key = "overlay.location",
         .control = Control::kToggle,
         .label = "Show after joining",
         .help = "A popup with where the server is.",
         .legacy_key = "overlay.server_info"},
        {.key = "overlay.location_flag",
         .control = Control::kToggle,
         .label = "Country flag",
         .help = "Instead of the country code.",
         .active_when_any = kNeedsLocation,
         .inactive_reason = "Needs the popup on"},
        {.key = "overlay.location_offset",
         .control = Control::kNumber,
         .label = "Distance from top",
         .help = "In pixels. 12 lines it up with the top bar.",
         .step = 1,
         .active_when_any = kNeedsLocation,
         .inactive_reason = "Needs the popup on"},
        Toggle("overlay.fps", "FPS", "The game's frame rate."),
        Toggle("overlay.ping", "Ping"),
        {.key = "overlay.position",
         .control = Control::kChoice,
         .label = "Position",
         .choices = kPositions,
         .active_when_any = kNeedsAStat,
         .inactive_reason = "Needs ping or FPS shown"},
        {.key = "overlay.update_interval_ms",
         .control = Control::kChoice,
         .label = "Update every",
         .help = "How often the frame rate and ping change.",
         .choices = kUpdateIntervals,
         .active_when_any = kNeedsAStat,
         .inactive_reason = "Needs ping or FPS shown"},
        {.key = "overlay.edit_key",
         .control = Control::kKey,
         .label = "Edit key",
         .help = "Press it in game to move and resize the overlays. They stay where you put them."},
        {.key = "overlay.keys",
         .control = Control::kToggle,
         .label = "Show keys and mouse",
         .help = "Nothing lights up while you type in the chat."},
        {.key = "overlay.keys_device",
         .control = Control::kChoice,
         .label = "Device",
         .help = "Auto shows whichever you used last.",
         .choices = kKeysDevices,
         .active_when_any = kNeedsKeys,
         .inactive_reason = "Needs keys and mouse shown"},
        {.key = "overlay.keys_controller",
         .control = Control::kChoice,
         .label = "Controller picture",
         .help = "Auto goes by the controller you use. Pick one if it gets yours wrong.",
         .choices = kKeysControllers,
         .active_when_any = kNeedsKeys,
         .inactive_reason = "Needs keys and mouse shown"},
        {.key = "overlay.keys_style",
         .control = Control::kChoice,
         .label = "Style",
         .choices = kKeysStyles,
         .active_when_any = kNeedsKeys,
         .inactive_reason = "Needs keys and mouse shown"},
        {.key = "overlay.keys_preset",
         .control = Control::kChoice,
         .label = "Keys",
         .help = "Movement is WASD and Space. Action adds Q, E, Shift and Ctrl. Full adds 1 to 4, Tab, R and F.",
         .choices = kKeysPresets,
         .active_when_any = kNeedsKeys,
         .inactive_reason = "Needs keys and mouse shown"},
        {.key = "overlay.keys_mouse",
         .control = Control::kChoice,
         .label = "Mouse",
         .help = "Movement is a dot that goes the way you move the mouse.",
         .choices = kKeysMice,
         .active_when_any = kNeedsKeys,
         .inactive_reason = "Needs keys and mouse shown"},
        Number("window.width", "Width", "Starting width, in desktop units."),
        Number("window.height", "Height", "Starting height, in desktop units."),
        Text("window.title", "Title"),
        Toggle("window.close_on_leave", "Close when leaving a game",
               "Closes Roblox once you leave a game, instead of going back to Roblox's home. A teleport to another "
               "place doesn't count."),
        Toggle("input.system_cursor", "System cursor",
               "Use your desktop's arrow, hand and text cursors instead of Roblox's or the ones picked in Visuals."),
        Toggle("input.anti_afk", "Anti-AFK",
               "Taps Scroll Lock after 10 minutes without input, so Roblox doesn't kick you for being idle."),
        {.key = "input.controller_deadzone",
         .control = Control::kSlider,
         .label = "Stick deadzone",
         .help = "Percent of a controller stick's travel ignored before it moves. 0 is off. Raise it if a stick "
                 "drifts; Roblox's own deadzone still applies.",
         .tip = "If your character moves when you aren't touching the stick,\n"
                "raise this until it stops. Leave it at 0 otherwise."},
        {.key = "font", .control = Control::kAction, .label = "Font", .action = Action::kPickFont},
        Toggle("assets.overlay", "Custom assets", "Use the files in the asset folder."),
        Toggle("assets.texture_overrides", "Texture overrides", "Use the replacement PNGs in the textures folder."),
        Act("asset_folder", Action::kOpenAssetFolder, "Open asset folder",
            "Files laid out like Roblox's Resources folder, such as content/fonts."),
        Act("textures_folder", Action::kOpenTexturesFolder, "Open textures folder",
            "Replacement textures, named by the texture they replace."),
        Tip(Pick("performance.gamemode", "GameMode", "Ask Feral GameMode to tune the system while you play.",
                 kGameMode),
            "Feral GameMode switches your system to a faster profile\n"
            "while you play. It must be installed to do anything."),
        Tip(Toggle("performance.mangohud", "MangoHud",
                   "Show the MangoHud overlay on Vulkan backends. MangoHud must be installed."),
            "An on-screen overlay with frame rate, frame times and CPU\n"
            "and GPU load. MangoHud must be installed."),
        Tip(Pick("graphics.renderer", "Renderer",
                 "How the game draws. Metal runs on Vulkan; OpenGL is slower and for GPUs where Metal misdraws.",
                 kRenderers),
            "Automatic uses Metal, unless your FFlags ask Roblox for\n"
            "OpenGL. Try OpenGL only if the game draws wrongly on Metal.\n"
            "Applies the next time the game starts."),
        Tip({.key = "performance.cpu_cores",
             .control = Control::kSlider,
             .label = "CPU cores",
             .help = "How many CPU threads the game may run on, fastest cores first. Roblox is told the same "
                     "number. All leaves every core to it."},
            "Leaves the rest of your CPU free for other apps, such as a\n"
            "stream or a call. Fewer cores can lower the frame rate.\n"
            "Counted in threads, as your system monitor shows them.\n"
            "Applies the next time the game starts."),
        Tip(Pick("performance.encode_thread", "Draw on a second thread",
                 "Turn Roblox's draw calls into Vulkan on a thread of their own, which frees its main thread.",
                 kEncodeThread),
            "Moves part of the drawing work off the game's main thread.\n"
            "Helps when the CPU holds the frame rate back. Automatic\n"
            "turns it on with 4 or more CPU threads."),
        Tip(Number("performance.memory_limit_mb", "Memory limit",
                   "Hard cap in MiB for Nightcap and Roblox. 0 is no cap.", 256),
            "The most memory the game may use. If it goes over, the game\n"
            "closes. Keeps a runaway game from slowing your whole system.\n"
            "0 means no limit."),
        {.key = "audio.output_device",
         .control = Control::kDevice,
         .label = "Output device",
         .choices = kOutputDevices},
        {.key = "audio.input_device",
         .control = Control::kDevice,
         .label = "Input device",
         .help = "Off keeps the microphone closed.",
         .choices = kInputDevices},
        Toggle("network.use_system_proxy", "Use the system proxy",
               "Follow the desktop's HTTP or SOCKS5 proxy in place of a fixed one."),
        {.key = "network.proxy",
         .control = Control::kHostPort,
         .label = "Fixed proxy (host:port)",
         .active_when_any = kFixedProxyEditable,
         .inactive_reason = "Off while the system proxy is used",
         .parts = kProxyParts,
         .unset_with = kProxyClears},
        {.key = "network.proxy_scheme",
         .control = Control::kChoice,
         .label = "Proxy type",
         .choices = kSchemes,
         .aliases = kSchemeAliases,
         .active_when_any = kNeedsProxyHost,
         .inactive_reason = "Needs a fixed proxy"},
        {.key = "network.proxy_username",
         .control = Control::kText,
         .label = "Proxy username",
         .help = "Leave empty if the proxy has no login.",
         .active_when_any = kNeedsProxyHost,
         .inactive_reason = "Needs a fixed proxy",
         .unset_with = kLoginClears,
         .companion = "network.proxy_password"},
        {.key = "network.proxy_password",
         .control = Control::kSecret,
         .label = "Proxy password",
         .help = "Saved as plain text in config.yaml.",
         .active_when_any = kNeedsUsername,
         .inactive_reason = "Needs a username",
         .unset_writes_empty = true},
        {.key = "network.ca_bundle",
         .control = Control::kFile,
         .label = "CA bundle (PEM)",
         .tip = "Only needed if a proxy or security tool checks your traffic\n"
                "with its own certificate. Pick that certificate file here\n"
                "so Roblox trusts it."},
        Toggle("integrations.discord_rpc.enabled", "Show activity",
               "Never signs in to Discord or reads an account token."),
        Toggle("integrations.discord_rpc.show_place_name", "Show the experience name"),
        Toggle("integrations.discord_rpc.show_elapsed_time", "Show elapsed time"),
        {.key = "integrations.discord_rpc.game_status",
         .control = Control::kToggle,
         .label = "Let games set their status",
         .help = "Games that support it show their own text and images, such as the round or map.",
         .tip = "Some games send their own status, like the round you're on.\n"
                "It replaces Nightcap's text while you play that game.",
         .active_when_any = kNeedsPlaceName,
         .inactive_reason = "Off while the experience name is hidden"},
        Tip(Pick("integrations.discord_rpc.app", "Discord app", "Which app your status shows as.", kDiscordApps),
            "Nightcap shows its own name and images.\n"
            "Roblox shows as Roblox itself, with the art Discord has\n"
            "for it."),
        Tip(Text("integrations.discord_rpc.application_id", "Application ID"),
            "The ID of your own Discord app, to show its name and images\n"
            "in your status. Leave empty to use the app picked above."),
        Toggle("integrations.discord_rpc.join.enabled", "Let friends join",
               "Adds a button that opens the experience you are in."),
        Toggle("integrations.discord_rpc.join.public_servers_only", "Public servers only",
               "Never share a private or reserved server."),
        Text("integrations.discord_rpc.join.button_label", "Button label"),
        Text("integrations.discord_rpc.text.title", "Title"),
        Text("integrations.discord_rpc.text.playing", "Playing"),
        Text("integrations.discord_rpc.text.state", "Second line"),
        Text("integrations.discord_rpc.text.browsing", "Browsing"),
        Text("integrations.discord_rpc.text.joining", "Joining"),
        Text("integrations.discord_rpc.text.unknown_place", "Unknown experience"),
        Text("integrations.discord_rpc.images.large", "Large image"),
        Text("integrations.discord_rpc.images.large_text", "Large image text"),
        Text("integrations.discord_rpc.images.small", "Small image"),
        Text("integrations.discord_rpc.images.small_text", "Small image text"),
        {.key = "updates.automatic",
         .control = Control::kToggle,
         .label = "Update Roblox automatically",
         .help = "The launcher installs new Roblox and Roblox Studio builds when it opens. On Studio's side, a new "
                 "Roblox waits until you switch to the Player's. It starts none while you play or Studio is open, but "
                 "a Studio download already running goes on. The first install and, with "
                 "this off, every update wait for Download, even when Roblox is too old to join games.",
         .default_value = true},
        {.key = "updates.nightcap_automatic",
         .control = Control::kToggle,
         .label = "Update Nightcap automatically",
         .help = "The launcher installs new Nightcap releases when it opens, never while you play. A Flatpak or "
                 "a distribution package updates through its package manager instead.",
         .default_value = true},
        Toggle("auth.keyring", "Keep the sign-in in the keyring",
               "Saves the Roblox sign-in in your desktop keyring, such as GNOME Keyring or KWallet, when one is "
               "running, and in a private file otherwise. If the keyring is locked when Nightcap starts, it asks for "
               "the keyring's password. Applies the next time Nightcap starts. Turned off, the sign-in moves back "
               "into the file, provided the keyring is unlocked then."),
        Toggle("launcher.open_game_directly", "Open straight into the game",
               "The app menu entry starts Roblox without the launcher. Open Launcher in the entry's menu still opens "
               "it, and Roblox links always go straight to the game."),
        Pick("launcher.after_play", "After Play",
             "What the launcher does once the game window shows. With Minimize to tray, closing it during a game "
             "puts it back there. Without a tray, it minimizes.",
             kAfterPlay),
        {.key = "launcher.reopen_after_game",
         .control = Control::kToggle,
         .label = "Reopen when the game closes",
         .help = "Brings the launcher back once the game ends, crashes included.",
         .active_when_any = kLeavesAfterPlay,
         .inactive_reason = "The launcher stays open"},
        Number("launcher.server_history", "Server history",
               "How many past servers Servers lists. 0 keeps none, and no play time either.", 5),
        Toggle("launcher.check_servers", "Check servers",
               "Rejoin first asks Roblox whether the public server is still running, with your sign-in, and joins "
               "another one if it has shut down."),
        Toggle("launcher.play_time", "Count play time",
               "Adds up the time you spend in each game and shows it on Servers. Kept on this computer only."),
        Toggle("launcher.desktop_colors", "Use your desktop's colors",
               "Follows your desktop's light or dark mode and accent in place of Nightcap's dark grey and purple."),
        {.key = "launcher.accent",
         .control = Control::kText,
         .label = "Accent",
         .help = "The color of Play, the current page and switches: the palette's own, one of the swatches or any "
                 "color you pick."},
        Pick("launcher.background", "Background",
             "A picture or an animated scene under the launcher's own background. Either moves while the "
             "launcher is on screen, and never while the game runs.",
             kBackgrounds),
        {.key = "launcher.background_scene",
         .control = Control::kChoice,
         .label = "Scene",
         .help = "Drawn live on the graphics card at half the window's resolution.",
         .choices = kScenes,
         .active_when_any = kShowsScene,
         .inactive_reason = "Needs the Scene background"},
        {.key = "launcher.background_file",
         .control = Control::kPicture,
         .label = "Picture",
         .help = "PNG, JPEG, WebP or GIF. GIFs and animated WebPs play at up to 30 frames a second.",
         .active_when_any = kShowsPicture,
         .inactive_reason = "Needs the Picture background",
         .file_filter = "Pictures (*.png *.jpg *.jpeg *.webp *.gif)"},
        {.key = "launcher.background_fit",
         .control = Control::kChoice,
         .label = "Fit",
         .help = "Fill covers the page area and crops the picture; Fit shows all of it.",
         .choices = kBackgroundFits,
         .active_when_any = kShowsPicture,
         .inactive_reason = "Needs the Picture background"},
        {.key = "launcher.background_dim",
         .control = Control::kSlider,
         .label = "Dim",
         .help = "How strongly the launcher's own background covers the picture or scene. Higher keeps the launcher's "
                 "look; lower shows more of what's behind.",
         .active_when_any = kShowsBackground,
         .inactive_reason = "Needs a background"},
        {.key = "launcher.background_blur",
         .control = Control::kSlider,
         .label = "Blur",
         .help = "Softens the picture behind the cards.",
         .active_when_any = kShowsPicture,
         .inactive_reason = "Needs the Picture background"},
        Pick("launcher.renderer", "Rendering",
             "Automatic draws on the CPU, which keeps the launcher light, and on the GPU only for a scene. GPU always "
             "uses the graphics card; CPU never does, so scenes can't show. A scene on the CPU reopens the launcher on "
             "the GPU; other changes apply when it next opens.",
             kLauncherRenderers),
        Toggle("launcher.blur_desktop", "Glass",
               "When Window opacity is below 100%, your desktop blurs what shows through the window, like frosted "
               "glass."),
        Toggle("launcher.system_title_bar", "Use the system title bar",
               "Gives the launcher your desktop's title bar in place of Nightcap's own."),
        {.key = "launcher.corner_radius",
         .control = Control::kSlider,
         .label = "Corner rounding",
         .help =
             "Rounds the launcher window's corners. Needs Nightcap's own title bar; your desktop shapes its own frame.",
         .active_when_any = kOwnTitleBar,
         .inactive_reason = "Needs Nightcap's title bar"},
        {.key = "launcher.window_opacity",
         .control = Control::kSlider,
         .label = "Window opacity",
         .help = "How solid the launcher's backgrounds are. Lower lets the desktop show through; text and buttons stay "
                 "solid. Goes down to 50%, or 20% with Glass on."},
        {.key = "launcher.text_size",
         .control = Control::kSlider,
         .label = "Text size",
         .help = "Makes the launcher's text and controls bigger or smaller."},
        Text("launch.wrapper", "Launch wrapper",
             "Programs the game starts through, such as gamemoderun or gamescope. %command% marks where Nightcap "
             "goes; without it, Nightcap goes last. Applies the next time the game starts."),
        Text("launch.environment", "Environment variables",
             "Variables the game starts with, one NAME=value a line. Applies the next time the game starts."),
        Toggle("runtime.headless", "Start without a window",
               "For testing. The game cannot be seen or played while this is on."),
        Toggle("runtime.app_menu_entry", "Show in the app menu",
               "Adds this AppImage to your app menu, with Settings. It opens Roblox links from the website unless "
               "another app already does. The entry follows the AppImage when you move it and run it again, and goes "
               "away when you delete it or install a Nightcap Mac package. Applies the next time Nightcap starts."),
        Toggle("runtime.do_not_disturb", "Do not disturb",
               "Remove pre-game annoyances. Applies the next time the game starts."),
        Pick("vr.mode", "VR",
             "Play in an OpenXR headset. When a headset is on starts in VR only if the OpenXR runtime reports one.",
             kVrModes),
        {.key = "vr.runtime",
         .control = Control::kChoiceOrFile,
         .label = "OpenXR runtime",
         .help = "Automatic uses the system's active runtime. Custom manifest takes a runtime's JSON file.",
         .tip = "The program that connects to your headset, such as SteamVR\n"
                "or Monado. Automatic uses the one your system has active.",
         .choices = kVrRuntimes},
        Tip(Number("vr.render_scale", "Render scale",
                   "Eye image size as a percentage of what the headset recommends. Lower is faster.", 5),
            "Each eye's image size, compared with what the headset suggests.\n"
            "Lower for more frames, higher for a sharper picture."),
        {.key = "vr.frame_rate_limit",
         .control = Control::kFrameRate,
         .label = "Frame rate limit",
         .help = "Headset lets the headset's refresh rate pace frames.",
         .choices = kVrFrameRates},
        Pick("vr.hand_pose", "Hands follow", "Pointing follows where the controller points; Grip follows the handle.",
             kVrHandPoses),
        Number("vr.hand_pitch", "Hand tilt", "Degrees added to Roblox's own hand tilt."),
        Number("vr.world_scale", "World scale", "Scales how far your head and hands move in the game.", 5),
        Pick("vr.srgb", "sRGB eyes",
             "Automatic uses sRGB, except on SteamVR. Change it if the headset looks too dark or "
             "too bright.",
             kVrSrgb),
        Toggle("vr.spatial_toolbar", "Floating toolbar",
               "Roblox's floating VR toolbar in games, in place of the bottom bar."),
        Act("roblox_cache", Action::kClearCache, "Clear Roblox cache",
            "Downloaded game assets. Settings and sign-in are kept."),
        Act("config_folder", Action::kOpenConfigFolder, "Open config folder",
            "Where config.yaml and fflags.json are kept."),
    };
    for (Setting& row : rows) {
        if (row.key.starts_with("overlay.") || row.key.starts_with("launcher.") || config::GameFollowsLive(row.key)) {
            row.applies = Applies::kLive;
        }
        const config::KeyInfo* info = config::FindConfigKey(row.key);
        if (info == nullptr) continue;
        if (row.control == Control::kNumber || row.control == Control::kSlider || row.control == Control::kFrameRate) {
            row.minimum = info->minimum;
            row.maximum = info->maximum;
        }
        row.default_value = ParseValue(row, info->default_text);
        if (row.key == "performance.cpu_cores") {
            row.maximum = std::clamp<std::int64_t>(sysconf(_SC_NPROCESSORS_ONLN), 1, config::kMaximumCpuCores);
        }
    }
    return rows;
}

}

std::span<const Setting> Catalogue() {
    static const std::vector<Setting> rows = Rows();
    return rows;
}

const Setting* FindSetting(std::string_view key) {
    const std::span<const Setting> rows = Catalogue();
    const auto found = std::ranges::find(rows, key, &Setting::key);
    return found == rows.end() ? nullptr : &*found;
}

}
