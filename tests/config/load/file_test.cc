// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include "config/load/checks.h"
#include "nightcap/config/bindable_keys.h"
#include "support/scratch.h"

namespace nightcap::config {
namespace {

namespace fs = std::filesystem;
using testing::Clean;
using testing::IgnoredKeys;
using testing::MapEnvironment;
using testing::Says;
using testing::Text;
using testing::Why;

TEST(ConfigLoadTest, UsesDefaultsWhenTheFileDoesNotExist) {
    const LoadResult loaded = Load(MapEnvironment(), "/does/not/exist/config.yaml");
    ASSERT_TRUE(loaded) << loaded.error;
    EXPECT_FALSE(loaded.file_loaded);
    EXPECT_EQ(loaded.settings.appearance.theme, Theme::kRoblox);
    EXPECT_TRUE(loaded.settings.discord_rpc.enabled);
}

TEST(ConfigLoadTest, RefusesASymlinkAndAnOversizedFile) {
    const test_support::ScratchDir scratch;
    const fs::path file = scratch.path() / "config.yaml";
    const fs::path link = scratch.path() / "link.yaml";
    test_support::WriteFile(file, "version: 1\n");
    fs::create_symlink(file, link);
    EXPECT_FALSE(Load(MapEnvironment(), link));

    test_support::WriteFile(file, std::string(1024 * 1024 + 1, '#'));
    const LoadResult oversized = Load(MapEnvironment(), file);
    EXPECT_FALSE(oversized);
    EXPECT_TRUE(Says(oversized.error, "1 MiB"));
}

TEST(ConfigLoadTest, AnUnknownValueInTheFileFallsBackToTheDefault) {
    const LoadResult loaded = Text("graphics:\n  vsync: auto\n");
    ASSERT_TRUE(loaded) << loaded.error;
    EXPECT_EQ(loaded.settings.graphics.vsync, Vsync::kOff);
    ASSERT_EQ(loaded.ignored.size(), 1u);
    EXPECT_TRUE(Says(loaded.ignored[0].reason, "graphics.vsync must be on or off"));
    EXPECT_EQ(Text("graphics:\n  vsync: on\n").settings.graphics.vsync, Vsync::kOn);
}

TEST(ConfigLoadTest, AnOldGameModeOnFallsBackToAuto) {
    const LoadResult loaded = Text("performance:\n  gamemode: on\n");
    ASSERT_TRUE(loaded) << loaded.error;
    EXPECT_EQ(loaded.settings.performance.gamemode, GameMode::kAuto);
    ASSERT_EQ(loaded.ignored.size(), 1u);
    EXPECT_TRUE(Says(loaded.ignored[0].reason, "performance.gamemode must be auto or off"));
}

TEST(ConfigLoadTest, ANightcap0xFileLoads) {
    const LoadResult loaded = Text(R"yaml(
version: 1
device:
  type: mobile
  name: Google Pixel 9 Pro
  touch: true
runtime:
  headless: false
  roblox_library: /opt/libroblox.so
auth:
  use_libsecret: true
appearance:
  theme: dark
graphics:
  backend: direct-vulkan
  frame_rate_limit: 144
  vsync: off
  texture_compression: true
  smooth_texture_loading: false
  small_texture_upscale: true
performance:
  multithreaded_rendering: false
  physics_worker_mode: throughput
  memory_limit_mb: 6144
  gamemode: auto
input:
  touch_enabled: false
  raw_mouse: true
compatibility:
  desktop_playability: true
overlay:
  server_info: notice
updates:
  automatic: true
  source: apk-pure
)yaml");
    ASSERT_TRUE(loaded) << loaded.error;
    EXPECT_FALSE(loaded.settings.auth.keyring);
    EXPECT_EQ(loaded.settings.appearance.theme, Theme::kDark);
    EXPECT_EQ(loaded.settings.graphics.frame_rate_limit, (FrameRateLimit{FrameRateLimit::Mode::kFixed, 144}));
    EXPECT_EQ(loaded.settings.graphics.vsync, Vsync::kOff);
    EXPECT_EQ(loaded.settings.performance.memory_limit_mb, 6144);
    EXPECT_TRUE(loaded.settings.overlay.location);

    const std::vector<std::string> android_only{
        "compatibility.desktop_playability",
        "device.name",
        "device.touch",
        "device.type",
        "graphics.backend",
        "graphics.small_texture_upscale",
        "graphics.smooth_texture_loading",
        "graphics.texture_compression",
        "input.raw_mouse",
        "input.touch_enabled",
        "performance.multithreaded_rendering",
        "performance.physics_worker_mode",
        "runtime.roblox_library",
    };
    EXPECT_EQ(IgnoredKeys(loaded), android_only);
    for (const IgnoredKey& skipped : loaded.ignored) {
        EXPECT_FALSE(skipped.unknown_key) << skipped.key;
        EXPECT_TRUE(Says(skipped.reason, "0.x"));
    }

    const LoadResult preset = Text("version: 1\ndevice: pc-windows-11\n");
    ASSERT_TRUE(preset) << preset.error;
    EXPECT_EQ(IgnoredKeys(preset), std::vector<std::string>{"device"});
}

TEST(ConfigLoadTest, AKeyAnEarlierReleaseReadStillLoads) {
    const LoadResult loaded = Text("version: 1\nperformance:\n  cull_small_shadows: false\n  gamemode: off\n");
    ASSERT_TRUE(loaded) << loaded.error;
    EXPECT_EQ(loaded.settings.performance.gamemode, GameMode::kOff);
    ASSERT_EQ(IgnoredKeys(loaded), std::vector<std::string>{"performance.cull_small_shadows"});
    EXPECT_FALSE(loaded.ignored[0].unknown_key);
    EXPECT_TRUE(loaded.ignored[0].retired);
    EXPECT_TRUE(Says(loaded.ignored[0].reason, "no longer used"));
    EXPECT_FALSE(Says(loaded.ignored[0].reason, "0.x"));
}

TEST(ConfigLoadTest, ASavedFrameGenerationSettingIsRetired) {
    const LoadResult loaded = Text("version: 1\ngraphics:\n  frame_generation: true\n  vsync: on\n");
    ASSERT_TRUE(loaded) << loaded.error;
    EXPECT_EQ(loaded.settings.graphics.vsync, Vsync::kOn);
    ASSERT_EQ(IgnoredKeys(loaded), std::vector<std::string>{"graphics.frame_generation"});
    EXPECT_TRUE(loaded.ignored[0].retired);
    EXPECT_TRUE(Says(loaded.ignored[0].reason, "no longer used"));
}

TEST(ConfigLoadTest, SavedFleasionSettingsAreRetired) {
    const LoadResult loaded = Text(R"yaml(
version: 1
integrations:
  fleasion:
    enabled: true
    proxy_mode: env
    proxy_port: 58443
    clear_cache_on_launch: true
    ca_certificate: /home/u/.config/Fleasion/proxy_ca/ca.crt
  discord_rpc:
    enabled: false
)yaml");
    ASSERT_TRUE(loaded) << loaded.error;
    EXPECT_FALSE(loaded.settings.discord_rpc.enabled);
    EXPECT_FALSE(EffectiveProxy(loaded.settings).has_value());
    EXPECT_EQ(IgnoredKeys(loaded), (std::vector<std::string>{
                                       "integrations.fleasion.ca_certificate",
                                       "integrations.fleasion.clear_cache_on_launch", "integrations.fleasion.enabled",
                                       "integrations.fleasion.proxy_mode", "integrations.fleasion.proxy_port"}));
    for (const auto& ignored : loaded.ignored) EXPECT_TRUE(ignored.retired) << ignored.key;
}

TEST(ConfigLoadTest, LoadsTypedSettings) {
    const LoadResult loaded = Text(R"yaml(
version: 1
runtime:
  headless: true
graphics:
  frame_rate_limit: unlimited
  present_mode: mailbox
  gpu: AMD Radeon 780M
assets:
  overlay: false
  texture_overrides: false
performance:
  gamemode: off
  mangohud: true
audio:
  output_device: "Speakers (USB)"
  input_device: disabled
input:
  system_cursor: true
window:
  width: 1920
  height: 1080
  title: Nightcap
  high_dpi: true
network:
  ca_bundle: /etc/ssl/custom.pem
)yaml");
    ASSERT_TRUE(Clean(loaded)) << Why(loaded);
    const Settings& settings = loaded.settings;
    EXPECT_TRUE(settings.runtime.headless);
    EXPECT_EQ(settings.graphics.frame_rate_limit.mode, FrameRateLimit::Mode::kUnlimited);
    EXPECT_EQ(settings.graphics.present_mode, PresentMode::kMailbox);
    EXPECT_EQ(settings.graphics.gpu, "AMD Radeon 780M");
    EXPECT_FALSE(settings.assets.overlay);
    EXPECT_FALSE(settings.assets.texture_overrides);
    EXPECT_EQ(settings.performance.gamemode, GameMode::kOff);
    EXPECT_TRUE(settings.performance.mangohud);
    EXPECT_EQ(settings.audio.output_device, "Speakers (USB)");
    EXPECT_FALSE(settings.audio.microphone_enabled());
    EXPECT_TRUE(settings.input.system_cursor);
    EXPECT_EQ(settings.window.width, 1920);
    EXPECT_EQ(settings.window.height, 1080);
    EXPECT_EQ(settings.window.title, "Nightcap");
    EXPECT_TRUE(settings.window.high_dpi);
    EXPECT_EQ(settings.network.ca_bundle, fs::path("/etc/ssl/custom.pem"));
}

TEST(ConfigLoadTest, TheStickDeadzoneIsOffByDefaultAndCapped) {
    EXPECT_EQ(Text("").settings.input.controller_deadzone, 0);
    const LoadResult set = Text("input:\n  controller_deadzone: 15\n");
    ASSERT_TRUE(Clean(set)) << Why(set);
    EXPECT_EQ(set.settings.input.controller_deadzone, 15);
    for (const std::string value : {"51", "-1", "5%"}) {
        const LoadResult bad = Text("input:\n  controller_deadzone: " + value + "\n");
        EXPECT_FALSE(Clean(bad)) << value;
        EXPECT_TRUE(Says(Why(bad), "input.controller_deadzone must be a whole number from 0 to 50"));
        EXPECT_EQ(bad.settings.input.controller_deadzone, 0);
    }
}

TEST(ConfigLoadTest, TheRendererIsAutomaticByDefaultAndSetsNightcapMetal) {
    EXPECT_EQ(Text("").settings.graphics.renderer, Renderer::kAuto);
    EXPECT_EQ(MetalVariable(Renderer::kAuto), std::nullopt);
    const LoadResult metal = Text("graphics:\n  renderer: metal\n");
    ASSERT_TRUE(Clean(metal)) << Why(metal);
    EXPECT_EQ(MetalVariable(metal.settings.graphics.renderer), "1");
    const LoadResult opengl = Text("graphics:\n  renderer: opengl\n");
    ASSERT_TRUE(Clean(opengl)) << Why(opengl);
    EXPECT_EQ(MetalVariable(opengl.settings.graphics.renderer), "0");
    const LoadResult bad = Text("graphics:\n  renderer: vulkan\n");
    EXPECT_FALSE(Clean(bad));
    EXPECT_TRUE(Says(Why(bad), "graphics.renderer must be auto, metal, or opengl")) << Why(bad);
    EXPECT_EQ(bad.settings.graphics.renderer, Renderer::kAuto);
}

TEST(ConfigLoadTest, CpuCoresAreAllByDefaultAndCapped) {
    EXPECT_EQ(Text("").settings.performance.cpu_cores, 0);
    const LoadResult set = Text("performance:\n  cpu_cores: 4\n");
    ASSERT_TRUE(Clean(set)) << Why(set);
    EXPECT_EQ(set.settings.performance.cpu_cores, 4);
    for (const std::string value : {"1025", "-1", "half"}) {
        const LoadResult bad = Text("performance:\n  cpu_cores: " + value + "\n");
        EXPECT_FALSE(Clean(bad)) << value;
        EXPECT_TRUE(Says(Why(bad), "performance.cpu_cores must be a whole number from 0 to 1024")) << Why(bad);
        EXPECT_EQ(bad.settings.performance.cpu_cores, 0);
    }
}

TEST(ConfigLoadTest, EveryBindableKeyHasItsOwnNameAndNumbers) {
    std::set<int> codes, linux_keys;
    std::set<std::string_view> names{"off"}, labels;
    for (const BindableKey& key : BindableKeys()) {
        EXPECT_TRUE(codes.insert(key.code).second) << key.name;
        EXPECT_TRUE(names.insert(key.name).second) << key.name;
        EXPECT_TRUE(labels.insert(key.label).second) << key.name;
        EXPECT_TRUE(key.code > kMouseKeys || linux_keys.insert(key.linux_key).second) << key.name;
    }
}

TEST(ConfigLoadTest, TheOverlayIsOffByDefaultAtTheBottomLeft) {
    const OverlaySettings defaults = Text("version: 1\n").settings.overlay;
    EXPECT_FALSE(defaults.location);
    EXPECT_FALSE(defaults.fps);
    EXPECT_EQ(defaults.position, OverlayPosition::kBottomLeft);
    EXPECT_EQ(defaults.location_offset, 12);
    EXPECT_FALSE(defaults.location_flag);
    EXPECT_EQ(defaults.edit_key, 65);
    EXPECT_EQ(Text("overlay:\n  edit_key: page_up\n").settings.overlay.edit_key, 75);
    EXPECT_EQ(Text("overlay:\n  edit_key: off\n").settings.overlay.edit_key, 0);
    EXPECT_EQ(Text("overlay:\n  edit_key: 5\n").settings.overlay.edit_key, 34);
    EXPECT_EQ(Text("overlay:\n  edit_key: left_alt\n").settings.overlay.edit_key, 226);
    EXPECT_EQ(Text("overlay:\n  edit_key: mouse_4\n").settings.overlay.edit_key, kMouseKeys + 4);
    EXPECT_TRUE(
        Says(Why(Text("overlay:\n  edit_key: escape\n")), "overlay.edit_key is not a key or mouse button: escape"));

    EXPECT_FALSE(defaults.keys);
    EXPECT_EQ(defaults.keys_style, KeysStyle::kKeycaps);
    EXPECT_EQ(defaults.keys_preset, KeysPreset::kAction);
    EXPECT_EQ(defaults.keys_mouse, KeysMouse::kMovement);
    EXPECT_EQ(defaults.keys_device, KeysDevice::kAuto);
    EXPECT_EQ(defaults.keys_controller, KeysController::kAuto);
    const LoadResult keys = Text(
        "overlay:\n  keys: true\n  keys_style: pill\n  keys_preset: full\n  keys_mouse: clicks\n"
        "  keys_device: controller\n  keys_controller: playstation\n");
    ASSERT_TRUE(Clean(keys)) << Why(keys);
    EXPECT_TRUE(keys.settings.overlay.keys);
    EXPECT_EQ(keys.settings.overlay.keys_style, KeysStyle::kPill);
    EXPECT_EQ(keys.settings.overlay.keys_preset, KeysPreset::kFull);
    EXPECT_EQ(keys.settings.overlay.keys_mouse, KeysMouse::kClicks);
    EXPECT_EQ(keys.settings.overlay.keys_device, KeysDevice::kController);
    EXPECT_EQ(keys.settings.overlay.keys_controller, KeysController::kPlayStation);

    const LoadResult set = Text(
        "overlay:\n  location: true\n  fps: true\n  position: top_right\n  location_offset: 40\n"
        "  location_flag: true\n");
    ASSERT_TRUE(Clean(set)) << Why(set);
    EXPECT_TRUE(set.settings.overlay.location);
    EXPECT_TRUE(set.settings.overlay.fps);
    EXPECT_EQ(set.settings.overlay.position, OverlayPosition::kTopRight);
    EXPECT_EQ(set.settings.overlay.location_offset, 40);
    EXPECT_TRUE(set.settings.overlay.location_flag);

    for (const std::string offset : {"201", "-1", "ten"}) {
        const LoadResult bad = Text("overlay:\n  location_offset: " + offset + "\n");
        EXPECT_FALSE(Clean(bad)) << offset;
        EXPECT_TRUE(Says(Why(bad), "overlay.location_offset must be a whole number from 0 to 200"));
        EXPECT_EQ(bad.settings.overlay.location_offset, 12);
    }
    for (const std::string line : {"location: notice", "position: middle", "position: top_left", "fps: always"}) {
        EXPECT_FALSE(Clean(Text("overlay:\n  " + line + "\n"))) << line;
    }
    EXPECT_TRUE(Says(Why(Text("overlay:\n  position: middle\n")),
                     "must be top_center, top_right, bottom_left, bottom_center, or bottom_right"));

    EXPECT_EQ(defaults.update_interval_ms, 500);
    EXPECT_EQ(Text("overlay:\n  update_interval_ms: 250\n").settings.overlay.update_interval_ms, 250);
    for (const std::string interval : {"100", "300", "5000", "1s"}) {
        const LoadResult bad = Text("overlay:\n  update_interval_ms: " + interval + "\n");
        EXPECT_FALSE(Clean(bad)) << interval;
        EXPECT_TRUE(Says(Why(bad), "must be 250, 500, 1000, 2000, or 4000")) << Why(bad);
        EXPECT_EQ(bad.settings.overlay.update_interval_ms, 500);
    }

    EXPECT_FALSE(Text("overlay:\n  server_info: off\n").settings.overlay.location);
    EXPECT_FALSE(Text("overlay:\n  server_info: always\n  location: false\n").settings.overlay.location);
    EXPECT_TRUE(Says(Why(Text("overlay:\n  server_info: banana\n")), "overlay.server_info"));
}

TEST(ConfigLoadTest, ReadsVrSettingsAndThe0xSwitch) {
    const LoadResult loaded = Text(R"yaml(
vr:
  mode: auto
  runtime: /opt/monado/openxr_monado.json
  render_scale: 150
  frame_rate_limit: 72
  hand_pose: grip
  hand_pitch: -15
  world_scale: 80
  srgb: off
  spatial_toolbar: false
)yaml");
    ASSERT_TRUE(Clean(loaded)) << Why(loaded);
    const VrSettings& vr = loaded.settings.vr;
    EXPECT_EQ(vr.mode, VrMode::kAuto);
    EXPECT_EQ(vr.runtime, "/opt/monado/openxr_monado.json");
    EXPECT_EQ(vr.render_scale, 150);
    EXPECT_EQ(vr.frame_rate_limit, (FrameRateLimit{FrameRateLimit::Mode::kFixed, 72}));
    EXPECT_EQ(vr.hand_pose, VrHandPose::kGrip);
    EXPECT_EQ(vr.hand_pitch, -15);
    EXPECT_EQ(vr.world_scale, 80);
    EXPECT_EQ(vr.srgb, VrSrgb::kOff);
    EXPECT_FALSE(vr.spatial_toolbar);

    const VrSettings defaults = Text("").settings.vr;
    EXPECT_EQ(defaults.mode, VrMode::kOff);
    EXPECT_EQ(defaults.runtime, "auto");
    EXPECT_EQ(defaults.render_scale, 100);
    EXPECT_TRUE(defaults.spatial_toolbar);

    for (const std::string line : {"render_scale: 10", "render_scale: 201", "hand_pitch: 91", "mode: maybe"}) {
        EXPECT_FALSE(Clean(Text("vr:\n  " + line + "\n"))) << line;
    }

    EXPECT_EQ(Text("vr:\n  enabled: true\n").settings.vr.mode, VrMode::kOn);
    EXPECT_EQ(Text("vr:\n  enabled: true\n  mode: auto\n").settings.vr.mode, VrMode::kAuto);
    EXPECT_TRUE(Clean(Text("vr:\n  enabled: false\n")));
    EXPECT_TRUE(Says(Why(Text("vr:\n  enabled: sometimes\n")), "vr.enabled"));
    EXPECT_EQ(Text("", MapEnvironment({{"NIGHTCAP_VR", "on"}})).settings.vr.mode, VrMode::kOn);
}

TEST(ConfigLoadTest, LeavesOutKeysAndValuesFromANewerBuild) {
    const LoadResult loaded = Text(R"yaml(
version: 1
graphics:
  vsync: off
  future_upscaler: fsr4
appearance:
  theme: sepia
future_section_key: 1
)yaml");
    ASSERT_TRUE(loaded) << loaded.error;
    EXPECT_EQ(loaded.settings.graphics.vsync, Vsync::kOff);
    EXPECT_EQ(loaded.settings.appearance.theme, Theme::kRoblox);
    EXPECT_EQ(IgnoredKeys(loaded), (std::vector<std::string>{"appearance.theme", "graphics.future_upscaler"}));
    for (const IgnoredKey& skipped : loaded.ignored) {
        EXPECT_EQ(skipped.unknown_key, skipped.key == "graphics.future_upscaler") << skipped.key;
    }
    EXPECT_EQ(loaded.ignored[0].value, "sepia");
    EXPECT_TRUE(Says(Why(loaded), "appearance.theme must be roblox, system, light, or dark"));
}

TEST(ConfigLoadTest, StillRefusesANewerFileVersionAndMalformedYaml) {
    const LoadResult newer = Text("version: 2\ngraphics:\n  vsync: off\n");
    EXPECT_FALSE(newer);
    EXPECT_TRUE(Says(newer.error, "version"));
    for (const char* malformed :
         {"graphics: [1, 2\n", "- a\n- b\n", "graphics: 5\n", "graphics:\n  vsync: on\n  vsync: off\n"}) {
        EXPECT_FALSE(Text(malformed)) << malformed;
    }
}

TEST(ConfigLoadTest, ABadValueKeepsTheDefault) {
    const LoadResult loaded = Text(R"yaml(
graphics:
  frame_rate_limit: fastest
window:
  high_dpi: yes
  width: 0
  title: ""
audio:
  output_device: ""
  input_device: "Mic\u0007"
input:
  system_cursor: [1]
)yaml");
    ASSERT_TRUE(loaded) << loaded.error;
    const std::string why = Why(loaded);
    for (const char* reason :
         {"graphics.frame_rate_limit is not supported: fastest", "window.high_dpi must be true",
          "window.width must be a positive integer", "window.title must not be empty",
          "audio.output_device must be non-empty", "audio.input_device must be non-empty",
          "input.system_cursor must be a scalar"}) {
        EXPECT_TRUE(Says(why, reason));
    }
    const Settings defaults;
    EXPECT_EQ(loaded.settings.graphics.frame_rate_limit, defaults.graphics.frame_rate_limit);
    EXPECT_EQ(loaded.settings.window.width, defaults.window.width);
    EXPECT_EQ(loaded.settings.audio.input_device, "default");
}

TEST(ConfigLoadTest, TheOldKeyringSwitchIsIgnored) {
    for (const std::string old : {"true", "false"}) {
        const LoadResult loaded = Text("auth:\n  use_libsecret: " + old + "\n");
        ASSERT_TRUE(Clean(loaded)) << Why(loaded);
        EXPECT_FALSE(loaded.settings.auth.keyring) << old;
    }
    const LoadResult on = Text("auth:\n  use_libsecret: false\n  keyring: true\n");
    ASSERT_TRUE(Clean(on)) << Why(on);
    EXPECT_TRUE(on.settings.auth.keyring);
}

TEST(ConfigLoadTest, TheBackgroundDimGoesUpTo95) {
    const LoadResult most = Text("launcher:\n  background_dim: 95\n");
    ASSERT_TRUE(Clean(most)) << Why(most);
    EXPECT_EQ(most.settings.launcher.background_dim, 95);
    EXPECT_FALSE(Clean(Text("launcher:\n  background_dim: 96\n")));
}

TEST(ConfigLoadTest, GlassIsOneSwitch) {
    EXPECT_FALSE(config::LauncherSettings{}.blur_desktop);
    const LoadResult on = Text("launcher:\n  blur_desktop: true\n");
    ASSERT_TRUE(Clean(on)) << Why(on);
    EXPECT_TRUE(on.settings.launcher.blur_desktop);
    // A config written while glass had a look still loads; the old line is only noted.
    const LoadResult old = Text("version: 1\nlauncher:\n  glass: frosted\n  blur_desktop: true\n");
    ASSERT_TRUE(old) << old.error;
    EXPECT_TRUE(old.settings.launcher.blur_desktop);
    EXPECT_EQ(IgnoredKeys(old), std::vector<std::string>{"launcher.glass"});
}

TEST(ConfigLoadTest, OnAutomaticOnlyASceneDrawsOnTheGpu) {
    const LoadResult scene = Text("launcher:\n  background: scene\n  background_scene: fireflies\n");
    ASSERT_TRUE(Clean(scene)) << Why(scene);
    EXPECT_EQ(scene.settings.launcher.background_scene, config::LauncherScene::kFireflies);
    EXPECT_TRUE(config::LauncherUsesGpu(scene.settings.launcher));
    EXPECT_FALSE(config::LauncherUsesGpu(config::LauncherSettings{}));
    const LoadResult cpu = Text("launcher:\n  background: scene\n  renderer: cpu\n");
    ASSERT_TRUE(Clean(cpu)) << Why(cpu);
    EXPECT_FALSE(config::LauncherUsesGpu(cpu.settings.launcher));
    const LoadResult gpu = Text("launcher:\n  renderer: gpu\n");
    ASSERT_TRUE(Clean(gpu)) << Why(gpu);
    EXPECT_TRUE(config::LauncherUsesGpu(gpu.settings.launcher));
}

TEST(ConfigLoadTest, TheLauncherAccentIsAColorOrEmpty) {
    const LoadResult chosen = Text("launcher:\n  accent: \"#4FA3d9\"\n");
    ASSERT_TRUE(Clean(chosen)) << Why(chosen);
    EXPECT_EQ(chosen.settings.launcher.accent, "#4fa3d9");
    const LoadResult theirs = Text("launcher:\n  accent: \"\"\n");
    ASSERT_TRUE(Clean(theirs)) << Why(theirs);
    EXPECT_EQ(theirs.settings.launcher.accent, "");
    for (const char* bad : {"blue", "#4fa3d", "#4fa3d9ff", "4fa3d9a", "#4fa3dg"}) {
        const LoadResult refused = Text(std::string("launcher:\n  accent: \"") + bad + "\"\n");
        EXPECT_TRUE(Says(Why(refused), "must be a color like #4fa3d9")) << bad << ": " << Why(refused);
        EXPECT_EQ(refused.settings.launcher.accent, "") << bad;
    }
    const LoadResult environment = Text("", MapEnvironment({{"NIGHTCAP_LAUNCHER_ACCENT", "#E0A030"}}));
    EXPECT_EQ(environment.settings.launcher.accent, "#e0a030");
}

}
}
