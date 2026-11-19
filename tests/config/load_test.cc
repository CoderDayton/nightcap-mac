// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/config/load.h"

#include <gtest/gtest.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "nightcap/config/bootstrap.h"
#include "support/map_environment.h"

namespace nightcap::config {
namespace {

using nightcap::test_support::MapEnvironment;

// A bad value in the file is left out, or fails the load when it cannot be.
// Either way the file did not load as written.
bool Clean(const LoadResult& loaded) { return loaded && loaded.ignored.empty(); }

std::string Why(const LoadResult& loaded) {
  std::string why = loaded.error;
  for (const IgnoredKey& ignored : loaded.ignored) why += (why.empty() ? "" : "; ") + ignored.reason;
  return why;
}

std::vector<std::string> IgnoredKeys(const LoadResult& loaded) {
  std::vector<std::string> keys;
  for (const IgnoredKey& ignored : loaded.ignored) keys.push_back(ignored.key);
  std::sort(keys.begin(), keys.end());
  return keys;
}

LoadResult Text(std::string_view text, const MapEnvironment& environment = MapEnvironment()) {
  return LoadText(environment, text);
}

class TemporaryDirectory {
 public:
  TemporaryDirectory() {
    char pattern[] = "/tmp/nightcap_config_XXXXXX";
    if (char* created = mkdtemp(pattern)) path_ = created;
  }
  ~TemporaryDirectory() {
    std::error_code error;
    std::filesystem::remove_all(path_, error);
  }
  std::filesystem::path Write(std::string_view contents) const {
    const std::filesystem::path file = path_ / "config.yaml";
    std::ofstream(file) << contents;
    return file;
  }
  const std::filesystem::path& path() const { return path_; }

 private:
  std::filesystem::path path_;
};

std::string ReadFile(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
}

TEST(ConfigBootstrapTest, CreatesAPrivateFirstRunFileThatLoadsCleanly) {
  TemporaryDirectory temporary;
  const std::filesystem::path file = temporary.path() / "nested/mocktail/config.yaml";
  const mode_t previous_umask = umask(0);
  const BootstrapResult bootstrapped = EnsureConfigFile(file);
  umask(previous_umask);

  ASSERT_TRUE(bootstrapped) << bootstrapped.error;
  EXPECT_TRUE(bootstrapped.created);
  struct stat metadata = {};
  ASSERT_EQ(lstat(file.c_str(), &metadata), 0);
  EXPECT_TRUE(S_ISREG(metadata.st_mode));
  EXPECT_EQ(metadata.st_mode & 0777, 0600u);
  ASSERT_EQ(lstat(file.parent_path().c_str(), &metadata), 0);
  EXPECT_EQ(metadata.st_mode & 0777, 0700u);
  EXPECT_EQ(ReadFile(file), DefaultConfigYaml());

  const LoadResult loaded = Load(MapEnvironment(), file);
  ASSERT_TRUE(Clean(loaded)) << Why(loaded);
  EXPECT_TRUE(loaded.file_loaded);
  const Settings& settings = loaded.settings;
  EXPECT_EQ(settings.appearance.theme, Theme::kRoblox);
  EXPECT_TRUE(settings.auth.keyring);
  EXPECT_EQ(settings.graphics.frame_rate_limit.mode, FrameRateLimit::Mode::kUnmanaged);
  EXPECT_EQ(settings.graphics.vsync, Vsync::kOff);
  EXPECT_EQ(settings.performance.memory_limit_mb, 0);
  EXPECT_EQ(settings.performance.gamemode, GameMode::kAuto);
  EXPECT_EQ(settings.audio.output_device, "default");
  EXPECT_EQ(settings.window.width, 1280);
}

TEST(ConfigBootstrapTest, TheFirstRunFileHasNoAndroidOnlyKeys) {
  const std::string defaults(DefaultConfigYaml());
  for (std::string_view retired : {"\ndevice:", " backend:", "texture_compression", "multithreaded_rendering",
                                   "physics_worker_mode", "roblox_library", "updates:"}) {
    EXPECT_EQ(defaults.find(retired), std::string::npos) << retired;
  }
  EXPECT_EQ(defaults.find("Mocktail"), std::string::npos);
}

TEST(ConfigBootstrapTest, CopiesThe0xFileAndLeavesItAlone) {
  TemporaryDirectory temporary;
  const std::filesystem::path old_file = temporary.path() / "mocktail/config.yaml";
  const std::filesystem::path new_file = temporary.path() / "nightcap/config.yaml";
  std::filesystem::create_directories(old_file.parent_path());
  std::ofstream(old_file) << "device: pc-windows-11\ngraphics:\n  vsync: off\n";
  const std::string before = ReadFile(old_file);

  BootstrapResult bootstrapped = EnsureConfigFile(new_file, old_file);
  ASSERT_TRUE(bootstrapped) << bootstrapped.error;
  EXPECT_TRUE(bootstrapped.created);
  EXPECT_TRUE(bootstrapped.imported);
  EXPECT_TRUE(bootstrapped.warning.empty()) << bootstrapped.warning;
  const std::string imported = "# device: pc-windows-11\ngraphics:\n  vsync: off\n";
  EXPECT_EQ(ReadFile(new_file), imported);
  EXPECT_TRUE(Clean(Load(MapEnvironment(), new_file)));
  EXPECT_EQ(ReadFile(old_file), before);
  struct stat metadata = {};
  ASSERT_EQ(stat(new_file.c_str(), &metadata), 0);
  EXPECT_EQ(metadata.st_mode & 0777, 0600u);

  // Once 1.0 has its own file, a later 0.x edit does not overwrite it.
  std::ofstream(old_file) << "graphics:\n  vsync: on\n";
  bootstrapped = EnsureConfigFile(new_file, old_file);
  ASSERT_TRUE(bootstrapped) << bootstrapped.error;
  EXPECT_FALSE(bootstrapped.created);
  EXPECT_EQ(ReadFile(new_file), imported);
}

TEST(ConfigBootstrapTest, WritesDefaultsWithoutA0xFileAndSkipsA0xSymlink) {
  TemporaryDirectory temporary;
  const std::filesystem::path new_file = temporary.path() / "nightcap/config.yaml";
  BootstrapResult bootstrapped = EnsureConfigFile(new_file, temporary.path() / "missing.yaml");
  ASSERT_TRUE(bootstrapped) << bootstrapped.error;
  EXPECT_FALSE(bootstrapped.imported);
  EXPECT_EQ(ReadFile(new_file), DefaultConfigYaml());

  const std::filesystem::path target = temporary.path() / "target.yaml";
  const std::filesystem::path link = temporary.path() / "link.yaml";
  std::ofstream(target) << "version: 1\n";
  ASSERT_EQ(::symlink(target.c_str(), link.c_str()), 0);
  const std::filesystem::path other = temporary.path() / "other/config.yaml";
  bootstrapped = EnsureConfigFile(other, link);
  ASSERT_TRUE(bootstrapped) << bootstrapped.error;
  EXPECT_TRUE(bootstrapped.created);
  EXPECT_FALSE(bootstrapped.imported);
  EXPECT_NE(bootstrapped.warning.find(link.string()), std::string::npos) << bootstrapped.warning;
  EXPECT_NE(bootstrapped.warning.find("symlink"), std::string::npos) << bootstrapped.warning;
  EXPECT_EQ(ReadFile(other), DefaultConfigYaml());
  EXPECT_EQ(ReadFile(target), "version: 1\n");
}

TEST(ConfigBootstrapTest, SkipsAnInvalidOrOversized0xFileWithAWarning) {
  TemporaryDirectory temporary;
  const std::filesystem::path old_file = temporary.path() / "old.yaml";
  for (const std::string& contents :
       {std::string("graphics: [\n"), std::string("version: 2\n"), std::string(1024 * 1024 + 1, '#')}) {
    std::ofstream(old_file, std::ios::trunc) << contents;
    const std::filesystem::path new_file = temporary.path() / std::to_string(contents.size()) / "config.yaml";
    const BootstrapResult bootstrapped = EnsureConfigFile(new_file, old_file);
    ASSERT_TRUE(bootstrapped) << bootstrapped.error;
    EXPECT_FALSE(bootstrapped.imported);
    EXPECT_NE(bootstrapped.warning.find(old_file.string()), std::string::npos) << bootstrapped.warning;
    EXPECT_EQ(ReadFile(new_file), DefaultConfigYaml());
    EXPECT_EQ(ReadFile(old_file), contents);
  }
}

TEST(ConfigBootstrapTest, PreservesAnExistingRegularFile) {
  TemporaryDirectory temporary;
  const std::filesystem::path regular = temporary.Write("user: settings\n");
  const BootstrapResult bootstrapped = EnsureConfigFile(regular);
  ASSERT_TRUE(bootstrapped) << bootstrapped.error;
  EXPECT_FALSE(bootstrapped.created);
  EXPECT_EQ(ReadFile(regular), "user: settings\n");
}

TEST(ConfigBootstrapTest, RejectsASymlinkAndANonRegularEntry) {
  TemporaryDirectory temporary;
  const std::filesystem::path target = temporary.path() / "owned.yaml";
  std::ofstream(target) << "owned: true\n";
  const std::filesystem::path symlink = temporary.path() / "linked.yaml";
  ASSERT_EQ(::symlink(target.c_str(), symlink.c_str()), 0);

  BootstrapResult bootstrapped = EnsureConfigFile(symlink);
  EXPECT_FALSE(bootstrapped);
  EXPECT_NE(bootstrapped.error.find("symlink"), std::string::npos);
  EXPECT_EQ(ReadFile(target), "owned: true\n");

  const std::filesystem::path directory = temporary.path() / "directory.yaml";
  ASSERT_TRUE(std::filesystem::create_directory(directory));
  bootstrapped = EnsureConfigFile(directory);
  EXPECT_FALSE(bootstrapped);
  EXPECT_NE(bootstrapped.error.find("regular file"), std::string::npos);
}

TEST(ConfigBootstrapTest, PublishesOnlyOneWinnerDuringAFirstRunRace) {
  TemporaryDirectory temporary;
  const std::filesystem::path file = temporary.path() / "race/config.yaml";
  std::vector<BootstrapResult> results(12);
  std::vector<std::thread> workers;
  for (std::size_t index = 0; index < results.size(); ++index) {
    workers.emplace_back([&file, &results, index] { results[index] = EnsureConfigFile(file); });
  }
  for (std::thread& worker : workers) worker.join();
  std::size_t created = 0;
  for (const BootstrapResult& result : results) {
    ASSERT_TRUE(result) << result.error;
    created += result.created ? 1 : 0;
  }
  EXPECT_EQ(created, 1u);
  EXPECT_EQ(ReadFile(file), DefaultConfigYaml());
}

TEST(ConfigLoadTest, UsesDefaultsWhenTheFileDoesNotExist) {
  const LoadResult loaded = Load(MapEnvironment(), "/does/not/exist/config.yaml");
  ASSERT_TRUE(loaded) << loaded.error;
  EXPECT_FALSE(loaded.file_loaded);
  EXPECT_EQ(loaded.settings.appearance.theme, Theme::kRoblox);
  EXPECT_TRUE(loaded.settings.discord_rpc.enabled);
}

TEST(ConfigLoadTest, RefusesASymlinkAndAnOversizedFile) {
  TemporaryDirectory temporary;
  const std::filesystem::path target = temporary.Write("version: 1\n");
  const std::filesystem::path link = temporary.path() / "link.yaml";
  ASSERT_EQ(::symlink(target.c_str(), link.c_str()), 0);
  EXPECT_FALSE(Load(MapEnvironment(), link));

  const std::filesystem::path large = temporary.Write(std::string(1024 * 1024 + 1, '#'));
  const LoadResult loaded = Load(MapEnvironment(), large);
  EXPECT_FALSE(loaded);
  EXPECT_NE(loaded.error.find("1 MiB"), std::string::npos);
}

TEST(ConfigLoadTest, AnUnknownValueInTheFileFallsBackToTheDefault) {
  const LoadResult loaded = Text("graphics:\n  vsync: auto\n");
  ASSERT_TRUE(loaded) << loaded.error;
  EXPECT_EQ(loaded.settings.graphics.vsync, Vsync::kOff);
  ASSERT_EQ(loaded.ignored.size(), 1u);
  EXPECT_NE(loaded.ignored[0].reason.find("graphics.vsync must be on or off"), std::string::npos);
  EXPECT_EQ(Text("graphics:\n  vsync: on\n").settings.graphics.vsync, Vsync::kOn);
}

TEST(ConfigLoadTest, AnOldGameModeOnFallsBackToAuto) {
  const LoadResult loaded = Text("performance:\n  gamemode: on\n");
  ASSERT_TRUE(loaded) << loaded.error;
  EXPECT_EQ(loaded.settings.performance.gamemode, GameMode::kAuto);
  ASSERT_EQ(loaded.ignored.size(), 1u);
  EXPECT_NE(loaded.ignored[0].reason.find("performance.gamemode must be auto or off"), std::string::npos)
      << loaded.ignored[0].reason;
}

// The file a Nightcap 0.x install already has: Android-only keys are listed
// and skipped, everything else loads.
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
  const Settings& settings = loaded.settings;
  EXPECT_TRUE(settings.auth.keyring);
  EXPECT_EQ(settings.appearance.theme, Theme::kDark);
  EXPECT_EQ(settings.graphics.frame_rate_limit, (FrameRateLimit{FrameRateLimit::Mode::kFixed, 144}));
  EXPECT_EQ(settings.graphics.vsync, Vsync::kOff);
  EXPECT_EQ(settings.performance.memory_limit_mb, 6144);
  EXPECT_TRUE(settings.overlay.location) << "server_info: notice turns the location popup on";
  EXPECT_EQ(IgnoredKeys(loaded),
            (std::vector<std::string>{"compatibility.desktop_playability", "device.name", "device.touch",
                                      "device.type", "graphics.backend", "graphics.small_texture_upscale",
                                      "graphics.smooth_texture_loading", "graphics.texture_compression",
                                      "input.raw_mouse", "input.touch_enabled",
                                      "performance.multithreaded_rendering",
                                      "performance.physics_worker_mode", "runtime.roblox_library"}));
  for (const IgnoredKey& ignored : loaded.ignored) {
    EXPECT_FALSE(ignored.unknown_key) << ignored.key;
    EXPECT_NE(ignored.reason.find("0.x"), std::string::npos) << ignored.reason;
  }
  const LoadResult preset = Text("version: 1\ndevice: pc-windows-11\n");
  ASSERT_TRUE(preset) << preset.error;
  EXPECT_EQ(IgnoredKeys(preset), std::vector<std::string>{"device"});
}

TEST(ConfigLoadTest, LoadsTypedSettings) {
  const LoadResult loaded = Text(R"yaml(
version: 1
runtime:
  headless: true
graphics:
  frame_rate_limit: unlimited
  present_mode: mailbox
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
  EXPECT_EQ(settings.network.ca_bundle, std::filesystem::path("/etc/ssl/custom.pem"));
}

TEST(ConfigLoadTest, TheOverlayIsOffByDefaultAtTheBottomLeft) {
  LoadResult loaded = Text("version: 1\n");
  ASSERT_TRUE(loaded) << loaded.error;
  EXPECT_FALSE(loaded.settings.overlay.location);
  EXPECT_FALSE(loaded.settings.overlay.fps);
  EXPECT_EQ(loaded.settings.overlay.position, OverlayPosition::kBottomLeft);
  EXPECT_EQ(loaded.settings.overlay.location_offset, 12);

  loaded = Text("overlay:\n  location: true\n  fps: true\n  position: top_right\n  location_offset: 40\n");
  ASSERT_TRUE(Clean(loaded)) << Why(loaded);
  EXPECT_TRUE(loaded.settings.overlay.location);
  EXPECT_TRUE(loaded.settings.overlay.fps);
  EXPECT_EQ(loaded.settings.overlay.position, OverlayPosition::kTopRight);
  EXPECT_EQ(loaded.settings.overlay.location_offset, 40);

  for (const char* offset : {"201", "-1", "ten"}) {
    loaded = Text(std::string("overlay:\n  location_offset: ") + offset + "\n");
    EXPECT_FALSE(Clean(loaded)) << offset;
    EXPECT_NE(Why(loaded).find("overlay.location_offset must be a whole number from 0 to 200"), std::string::npos);
    EXPECT_EQ(loaded.settings.overlay.location_offset, 12);
  }
  for (const char* bad : {"location: notice", "position: middle", "position: top_left", "fps: always"}) {
    loaded = Text(std::string("overlay:\n  ") + bad + "\n");
    EXPECT_FALSE(Clean(loaded)) << bad;
  }
  EXPECT_NE(Why(Text("overlay:\n  position: middle\n")).find("must be top_center, top_right, bottom_left, "
                                                             "bottom_center, or bottom_right"),
            std::string::npos);

  EXPECT_FALSE(Text("overlay:\n  server_info: off\n").settings.overlay.location);
  EXPECT_FALSE(Text("overlay:\n  server_info: always\n  location: false\n").settings.overlay.location);
  loaded = Text("overlay:\n  server_info: banana\n");
  EXPECT_NE(Why(loaded).find("overlay.server_info"), std::string::npos);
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
  for (const IgnoredKey& ignored : loaded.ignored) {
    EXPECT_EQ(ignored.unknown_key, ignored.key == "graphics.future_upscaler") << ignored.key;
  }
  EXPECT_EQ(loaded.ignored[0].value, "sepia");
  EXPECT_NE(Why(loaded).find("appearance.theme must be roblox, system, light, or dark"), std::string::npos);
}

TEST(ConfigLoadTest, StillRefusesANewerFileVersionAndMalformedYaml) {
  LoadResult loaded = Text("version: 2\ngraphics:\n  vsync: off\n");
  EXPECT_FALSE(loaded);
  EXPECT_NE(loaded.error.find("version"), std::string::npos);
  EXPECT_FALSE(Text("graphics: [1, 2\n"));
  EXPECT_FALSE(Text("- a\n- b\n"));
  EXPECT_FALSE(Text("graphics: 5\n"));
  EXPECT_FALSE(Text("graphics:\n  vsync: on\n  vsync: off\n"));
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
  for (const char* message : {"graphics.frame_rate_limit is not supported: fastest", "window.high_dpi must be true",
                              "window.width must be a positive integer", "window.title must not be empty",
                              "audio.output_device must be non-empty", "audio.input_device must be non-empty",
                              "input.system_cursor must be a scalar"}) {
    EXPECT_NE(why.find(message), std::string::npos) << message << " in " << why;
  }
  const Settings defaults;
  EXPECT_EQ(loaded.settings.graphics.frame_rate_limit, defaults.graphics.frame_rate_limit);
  EXPECT_EQ(loaded.settings.window.width, defaults.window.width);
  EXPECT_EQ(loaded.settings.audio.input_device, "default");
}

TEST(ConfigLoadTest, TheEnvironmentOverridesTheFile) {
  const MapEnvironment environment({
      {"NIGHTCAP_FRAME_RATE_LIMIT", "144"},
      {"NIGHTCAP_VSYNC", "off"},
      {"NIGHTCAP_PRESENT_MODE", "immediate"},
      {"NIGHTCAP_MEMORY_LIMIT_MB", "8192"},
      {"NIGHTCAP_GAMEMODE", "off"},
      {"NIGHTCAP_AUDIO_OUTPUT_DEVICE", "Environment Headset"},
      {"NIGHTCAP_WIN_HIGH_DPI", "0"},
      {"NIGHTCAP_SYSTEM_CURSOR", "on"},
      {"NIGHTCAP_HTTP_PROXY_HOST", "env-proxy.example.test"},
      {"NIGHTCAP_HTTP_PROXY_PORT", "1080"},
      {"NIGHTCAP_THEME", ""},
  });
  const LoadResult loaded = Text(R"yaml(
appearance:
  theme: light
graphics:
  frame_rate_limit: 60
  vsync: on
  present_mode: fifo
performance:
  memory_limit_mb: 4096
  gamemode: auto
audio:
  output_device: YAML Speakers
window:
  high_dpi: true
network:
  proxy_host: yaml-proxy.example.test
  proxy_port: 8080
)yaml",
                                 environment);
  ASSERT_TRUE(Clean(loaded)) << Why(loaded);
  const Settings& settings = loaded.settings;
  EXPECT_EQ(settings.graphics.frame_rate_limit.fixed_fps, 144);
  EXPECT_EQ(settings.graphics.vsync, Vsync::kOff);
  EXPECT_EQ(settings.graphics.present_mode, PresentMode::kImmediate);
  EXPECT_EQ(settings.performance.memory_limit_mb, 8192);
  EXPECT_EQ(settings.performance.gamemode, GameMode::kOff);
  EXPECT_EQ(settings.audio.output_device, "Environment Headset");
  EXPECT_FALSE(settings.window.high_dpi);
  EXPECT_TRUE(settings.input.system_cursor);
  EXPECT_EQ(settings.appearance.theme, Theme::kLight) << "an empty variable is unset";
  const std::optional<network::Proxy> proxy = EffectiveProxy(settings);
  ASSERT_TRUE(proxy.has_value());
  EXPECT_EQ(proxy->host, "env-proxy.example.test");
  EXPECT_EQ(proxy->port, 1080);
}

TEST(ConfigLoadTest, ABadEnvironmentVariableIsIgnoredForTheFilesValue) {
  LoadResult loaded = Text("graphics:\n  vsync: on\n", MapEnvironment({{"NIGHTCAP_VSYNC", "auto"}}));
  ASSERT_TRUE(loaded) << loaded.error;
  EXPECT_EQ(loaded.settings.graphics.vsync, Vsync::kOn) << "the file's value stands";
  ASSERT_EQ(loaded.ignored.size(), 1u);
  EXPECT_EQ(loaded.ignored[0].key, "NIGHTCAP_VSYNC");
  EXPECT_NE(loaded.ignored[0].reason.find("NIGHTCAP_VSYNC must be on or off"), std::string::npos);
  EXPECT_TRUE(loaded.ignored[0].value.empty()) << "the rejected value is not echoed";

  loaded = Text("", MapEnvironment({{"NIGHTCAP_VSYNC", "sideways"}}));
  ASSERT_TRUE(loaded) << loaded.error;
  EXPECT_EQ(loaded.settings.graphics.vsync, Vsync::kOff) << "the default";

  loaded = Text("", MapEnvironment({{"NIGHTCAP_AUDIO_OUTPUT_DEVICE", "Speaker\nInjected"}}));
  ASSERT_TRUE(loaded) << loaded.error;
  EXPECT_EQ(loaded.settings.audio.output_device, "default");
}

TEST(ConfigLoadTest, DiscordPresenceFieldsMayBeEmptyButNotHoldControlBytes) {
  LoadResult loaded = Text(R"yaml(
integrations:
  discord_rpc:
    text:
      state: ""
      title: ""
    images:
      large: ""
)yaml");
  ASSERT_TRUE(Clean(loaded)) << Why(loaded);
  EXPECT_EQ(loaded.settings.discord_rpc.text.state, "");
  EXPECT_EQ(loaded.settings.discord_rpc.text.title, "");
  EXPECT_EQ(loaded.settings.discord_rpc.images.large, "");

  loaded = Text("integrations:\n  discord_rpc:\n    text:\n      playing: \"\"\n      state: \"a\\nb\"\n");
  EXPECT_NE(Why(loaded).find("text.playing must be non-empty"), std::string::npos);
  EXPECT_NE(Why(loaded).find("text.state must be bounded"), std::string::npos);
  loaded = Text("integrations:\n  discord_rpc:\n    application_id: 12345\n");
  EXPECT_NE(Why(loaded).find("must be a Discord snowflake"), std::string::npos);
  loaded = Text("integrations:\n  discord_rpc:\n    application_id: \"123456789012345678\"\n    join:\n      enabled: false\n");
  ASSERT_TRUE(Clean(loaded)) << Why(loaded);
  EXPECT_EQ(loaded.settings.discord_rpc.application_id, "123456789012345678");
  EXPECT_FALSE(loaded.settings.discord_rpc.join_enabled);
}

TEST(ConfigLoadTest, RefusesAnIncompleteOrInvalidProxy) {
  LoadResult loaded = Text("network:\n  proxy_host: proxy.example.test\n");
  EXPECT_FALSE(loaded);
  EXPECT_NE(loaded.error.find("configured together"), std::string::npos);
  loaded = Text("network:\n  proxy_host: http://proxy.example.test\n  proxy_port: 8080\n");
  EXPECT_FALSE(loaded);
  EXPECT_NE(loaded.error.find("without a scheme"), std::string::npos);
  EXPECT_FALSE(Text("network:\n  proxy_host: proxy.example.test/path\n  proxy_port: 8080\n"));
  EXPECT_FALSE(Text("network:\n  proxy_host: a\n  proxy_port: 1\n  proxy_username: user\n"));
  EXPECT_FALSE(Text("network:\n  use_system_proxy: true\n  proxy_host: a\n  proxy_port: 1\n"));
}

// A bad proxy must stop the load, not drop the proxy and connect directly.
TEST(ConfigLoadTest, ABadProxyIsNeverLeftOut) {
  const LoadResult loaded = Text("network:\n  proxy_host: proxy.example\n  proxy_port: 65536\n");
  EXPECT_FALSE(loaded);
  EXPECT_TRUE(loaded.ignored.empty());
  EXPECT_NE(loaded.error.find("1 to 65535"), std::string::npos);
}

TEST(ConfigLoadTest, LoadsTheSystemProxyFlagWithoutAFixedEndpoint) {
  const LoadResult loaded = Text("network:\n  use_system_proxy: true\n");
  ASSERT_TRUE(Clean(loaded)) << Why(loaded);
  EXPECT_TRUE(loaded.settings.network.use_system_proxy);
  EXPECT_FALSE(EffectiveProxy(loaded.settings).has_value());
}

TEST(ConfigLoadTest, FleasionRoutesThroughItsLoopbackPort) {
  const std::string file =
      "integrations:\n  fleasion:\n    enabled: true\n    proxy_mode: env\n"
      "    proxy_port: 59443\n    ca_certificate: /tmp/fleasion-ca.crt\n    clear_cache_on_launch: true\n";
  LoadResult loaded = Text(file);
  ASSERT_TRUE(Clean(loaded)) << Why(loaded);
  EXPECT_TRUE(loaded.settings.fleasion.enabled);
  EXPECT_TRUE(loaded.settings.fleasion.clear_cache_on_launch);
  EXPECT_EQ(loaded.settings.fleasion.ca_certificate, std::filesystem::path("/tmp/fleasion-ca.crt"));
  std::optional<network::Proxy> proxy = EffectiveProxy(loaded.settings);
  ASSERT_TRUE(proxy.has_value());
  EXPECT_EQ(proxy->host, "127.0.0.1");
  EXPECT_EQ(proxy->port, 59443);

  loaded = Text(file, MapEnvironment({{"NIGHTCAP_FLEASION_ENABLED", "0"}}));
  ASSERT_TRUE(loaded) << loaded.error;
  EXPECT_FALSE(EffectiveProxy(loaded.settings).has_value());

  loaded = Text("integrations:\n  fleasion:\n    enabled: true\n    proxy_mode: hosts\n");
  ASSERT_TRUE(Clean(loaded)) << Why(loaded);
  EXPECT_FALSE(EffectiveProxy(loaded.settings).has_value());
}

TEST(ConfigLoadTest, FleasionRefusesBadSettingsAndOtherProxies) {
  for (const char* setting : {"proxy_port: 0", "proxy_port: 65536", "proxy_port: 123x", "proxy_mode: invalid",
                              "ca_certificate: relative.pem", "clear_cache_on_launch: sometimes"}) {
    EXPECT_FALSE(Clean(Text(std::string("integrations:\n  fleasion:\n    enabled: true\n    ") + setting + "\n")))
        << setting;
  }
  const std::string enabled = "integrations:\n  fleasion:\n    enabled: true\n";
  EXPECT_FALSE(Text(enabled, MapEnvironment({{"NIGHTCAP_USE_SYSTEM_PROXY", "1"}})));
  EXPECT_FALSE(
      Text(enabled, MapEnvironment({{"NIGHTCAP_HTTP_PROXY_HOST", "other"}, {"NIGHTCAP_HTTP_PROXY_PORT", "3128"}})));
  EXPECT_TRUE(Text(enabled, MapEnvironment({{"NIGHTCAP_HTTP_PROXY_HOST", "127.0.0.1"},
                                            {"NIGHTCAP_HTTP_PROXY_PORT", "58443"}})));
}

TEST(ConfigLoadTest, TheOldKeyringSwitchGivesWayToTheKeyringDefault) {
  for (const char* old : {"true", "false"}) {
    const LoadResult loaded = Text(std::string("auth:\n  use_libsecret: ") + old + "\n");
    ASSERT_TRUE(Clean(loaded)) << Why(loaded);
    EXPECT_TRUE(loaded.settings.auth.keyring) << old;
  }
  const LoadResult off = Text("auth:\n  use_libsecret: true\n  keyring: false\n");
  ASSERT_TRUE(Clean(off)) << Why(off);
  EXPECT_FALSE(off.settings.auth.keyring);
}

class ConfigExportTest : public testing::Test {
 protected:
  void TearDown() override {
    for (const char* name : {"NIGHTCAP_VSYNC", "NIGHTCAP_KEYRING", "NIGHTCAP_HTTP_PROXY_HOST",
                             "NIGHTCAP_HTTP_PROXY_PORT", "NIGHTCAP_HTTP_PROXY_SCHEME", "NIGHTCAP_HTTP_PROXY_USERNAME",
                             "NIGHTCAP_HTTP_PROXY_PASSWORD", "NIGHTCAP_CA_BUNDLE", "http_proxy", "https_proxy",
                             "all_proxy", "no_proxy", "NO_PROXY", "NIGHTCAP_FRAME_RATE_LIMIT"}) {
      unsetenv(name);
    }
  }
};

class ProcessEnvironment final : public runtime::Environment {
 public:
  std::optional<std::string> Get(std::string_view name) const override {
    const char* value = std::getenv(std::string(name).c_str());
    return value == nullptr ? std::nullopt : std::optional<std::string>(value);
  }
};

TEST_F(ConfigExportTest, WhatIsExportedLoadsBackTheSame) {
  const LoadResult loaded = Text(R"yaml(
auth:
  keyring: false
graphics:
  vsync: off
  frame_rate_limit: display
network:
  proxy_host: proxy.example.test
  proxy_port: 3128
  proxy_scheme: socks5
  proxy_username: "a b"
  proxy_password: "p@ss"
)yaml");
  ASSERT_TRUE(Clean(loaded)) << Why(loaded);
  std::string error;
  ASSERT_TRUE(ExportEnvironment(loaded.settings, &error)) << error;
  EXPECT_STREQ(std::getenv("NIGHTCAP_KEYRING"), "0");
  EXPECT_STREQ(std::getenv("NIGHTCAP_VSYNC"), "off");
  EXPECT_STREQ(std::getenv("NIGHTCAP_FRAME_RATE_LIMIT"), "display");
  EXPECT_STREQ(std::getenv("NIGHTCAP_HTTP_PROXY_SCHEME"), "socks5h");
  EXPECT_STREQ(std::getenv("all_proxy"), "socks5h://a%20b:p%40ss@proxy.example.test:3128");
  EXPECT_EQ(std::getenv("NIGHTCAP_CA_BUNDLE"), nullptr);

  const LoadResult again = LoadText(ProcessEnvironment(), "");
  ASSERT_TRUE(again) << again.error;
  EXPECT_FALSE(again.settings.auth.keyring);
  EXPECT_EQ(again.settings.graphics.vsync, Vsync::kOff);
  EXPECT_EQ(again.settings.graphics.frame_rate_limit.mode, FrameRateLimit::Mode::kDisplay);
  EXPECT_EQ(EffectiveProxy(again.settings)->host, "proxy.example.test");
}

}  // namespace
}  // namespace nightcap::config
