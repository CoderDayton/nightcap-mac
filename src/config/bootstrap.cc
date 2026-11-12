// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/config/bootstrap.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "nightcap/config/store.h"
#include "nightcap/runtime/text_file.h"

namespace nightcap::config {
namespace {

constexpr std::string_view kDefaultConfig =
    R"yaml(# Nightcap configuration.
# The file is created once with mode 0600. Nightcap never replaces your edits.

# Integer: configuration schema version. Only version 1 is supported.
version: 1

runtime:
  # Boolean (default: false): start without a visible SDL window.
  headless: false

auth:
  # Boolean (default: false): keep Roblox's keychain items in the desktop
  # keyring (GNOME Keyring, KWallet) instead of a private file.
  use_libsecret: false

appearance:
  # String (default: roblox): use Roblox's saved account theme. Supported
  # overrides: dark, light, or system (follow the desktop color scheme).
  theme: roblox

graphics:
  # Optional string or integer: Nightcap frame-rate override. Leave commented
  # (or use -1) to let Roblox Basic Settings own the cap. Supported overrides:
  # display, unlimited, or any positive integer. Values up to 240 are forwarded
  # to DFIntTaskSchedulerTargetFps; unlimited and higher values set FramerateCap
  # in Roblox's own settings, since Roblox stops the scheduler flag at 240.
  # frame_rate_limit: -1
  # Optional presentation synchronization override: auto, on, or off. auto
  # presents through the lowest-latency synchronized mode the driver offers
  # unless frame_rate_limit is unlimited.
  # vsync: off

assets:
  # Boolean (default: true): use asset_overlay's cursors, fonts and sky.
  overlay: true
  # Boolean (default: true): use the PNGs in the textures folder.
  texture_overrides: true

performance:
  # Integer MiB (default: 0): hard RAM cap for the Nightcap process tree.
  # 0 disables the cap. cgroup v2 also disables swap; other Linux systems use
  # an RSS+swap watchdog. 6144 is a conservative starting point for 32 GiB RAM.
  memory_limit_mb: 0
  # String (default: auto): request Feral GameMode when its host daemon and
  # client library are available. Supported values: auto, on, off.
  gamemode: auto
  mangohud: false

audio:
  # String (default: default): `default` follows the host system output.
  # To pin output, copy an exact SDL device name printed during startup.
  output_device: default
  # String (default: default): input device name, `id:<number>` printed during
  # startup, or `disabled`. IDs disambiguate duplicate names but may change
  # between boots; prefer the exact device name when it is unique.
  input_device: default

input:
  # Boolean (default: false): send mouse look deltas in the host's own units.
  # They are otherwise scaled by the window's pixel density divided by the
  # desktop display scale, which cancels to 1.0 unless fractional scaling makes
  # the two disagree. Turn this on when first-person aiming feels too slow or
  # too fast under fractional scaling. The pointer position is unaffected.
  raw_mouse: false
  # Boolean (default: false): use the desktop's cursor theme for the arrow,
  # hand and text cursors instead of Roblox's pictures.
  system_cursor: false
  # Boolean (default: false): only for desktop cursor effects, like Hyprland
  # plugins. The desktop draws a game's own cursor instead of Roblox; the
  # shift lock cursor stays Roblox's. Most people should leave this off.
  hardware_cursor: false

overlay:
  # Boolean (default: false): show the game server's location for a few
  # seconds after each join, at the top center. Looks the server up at
  # ipinfo.io only while this is on.
  location: false
  # Integer (default: 12, 0-200): the location popup's distance from the top,
  # in pixels. 12 lines it up with Roblox's top bar.
  location_offset: 12
  # Booleans (default: false): keep the frame rate and ping on screen in game.
  fps: false
  ping: false
  # String (default: bottom_left): where the frame rate and ping go:
  # top_center, top_right, bottom_left, bottom_center, or bottom_right.
  position: bottom_left

integrations:
  fleasion:
    # Boolean (default: false): trust Fleasion's CA without editing Roblox files.
    enabled: false
    # String: match Fleasion's routing mode: env or hosts.
    proxy_mode: env
    # Integer: Fleasion's local HTTP proxy port in env mode.
    proxy_port: 58443
    # Boolean (default: false): clear Roblox's downloaded game assets at each
    # launch so Fleasion's replacements load. Settings and sign-in are kept.
    clear_cache_on_launch: false
    # Optional absolute public CA path. Default: $XDG_CONFIG_HOME/Fleasion/proxy_ca/ca.crt
    # or ~/.config/Fleasion/proxy_ca/ca.crt. Never select ca.key.
    # ca_certificate: /home/user/.config/Fleasion/proxy_ca/ca.crt
  discord_rpc:
    # Boolean (default: true): publish Nightcap activity to Discord Desktop.
    # This never signs in to Discord and never reads an account token.
    enabled: true
    # Boolean (default: true): show the current Roblox experience name.
    show_place_name: true
    # Boolean (default: true): show how long the current session has run.
    show_elapsed_time: true
    join:
      # Boolean (default: true): let friends open the current experience. When
      # Roblox provides a public server ID, the button targets that server.
      enabled: true
      # Boolean (default: true): never expose private or reserved joins.
      public_servers_only: true
      # button_label: Join Server
    # English defaults. Uncomment only the lines you want to customize.
    # Text and image fields accept {place_name}, {place_icon}, and
    # {creator_name}. A field that expands an empty placeholder is left out,
    # and a "" title shows the app name.
    # title, state, and the images fields may be "" to hide them.
    # text:
    #   browsing: Browsing experiences
    #   joining: Joining an experience
    #   playing: "Playing {place_name}"
    #   state: "by {creator_name}"
    #   unknown_place: Unknown experience
    #   title: Roblox
    # Images take an https:// URL, or an asset key uploaded to application_id.
    # large: "" hides both images; the small image needs a large one.
    # images:
    #   large: "{place_icon}"
    #   large_text: "{place_name}"
    #   small: roblox_small
    #   small_text: Roblox
    # Advanced: overrides the application bundled by the package maintainer.
    # application_id: 123456789012345678

window:
  # Integer (default: 1280): initial window width in logical desktop units.
  width: 1280
  # Integer (default: 720): initial window height in logical desktop units.
  height: 720
  # String (default: Roblox): window title.
  title: Roblox
  # Boolean (default: false): render at physical display-pixel density instead
  # of the logical desktop resolution. Enable only for sharper high-DPI output.
  high_dpi: false

network:
  # Boolean (default: false): follow the host HTTP/SOCKS5 proxy and
  # automatically use its current port. Do not combine with a fixed proxy.
  use_system_proxy: false
  # Optional fixed HTTP/SOCKS5 proxy. Uncomment host and port together.
  # The host must not contain a scheme such as http://.
  # proxy_scheme: http
  # String (optional, default: disabled): proxy host name or IP address.
  # proxy_host: 127.0.0.1
  # Integer (optional, default: disabled): proxy TCP port from 1 to 65535.
  # proxy_port: 8080
  # proxy_username: "user"
  # proxy_password: "password"
  # Absolute path (optional): custom PEM CA bundle. Nightcap reads this file
  # directly and does not replace it during Roblox updates.
  # ca_bundle: /home/user/.config/nightcap/cacert.pem
)yaml";

using runtime::ErrnoMessage;

bool InspectExistingConfig(const std::filesystem::path& config_file,
                           bool* exists, std::string* error) {
  struct stat metadata = {};
  if (lstat(config_file.c_str(), &metadata) != 0) {
    if (errno == ENOENT) {
      *exists = false;
      return true;
    }
    *error = ErrnoMessage("cannot inspect first-run configuration", errno);
    return false;
  }
  *exists = true;
  if (!S_ISREG(metadata.st_mode)) {
    *error = S_ISLNK(metadata.st_mode)
                 ? "refusing symlink runtime configuration"
                 : "runtime configuration must be a regular file";
    return false;
  }
  return true;
}

}  // namespace

std::string_view DefaultConfigYaml() { return kDefaultConfig; }

BootstrapResult EnsureConfigFile(const std::filesystem::path& config_file, const std::filesystem::path& from_0x) {
  BootstrapResult result;
  if (config_file.empty() || config_file.filename().empty()) {
    result.error = "first-run configuration path must name a file";
    return result;
  }

  bool exists = false;
  if (!InspectExistingConfig(config_file, &exists, &result.error)) {
    return result;
  }
  if (exists) {
    return result;
  }

  std::string contents(kDefaultConfig);
  if (!from_0x.empty()) {
    bool found = false;
    if (!InspectExistingConfig(from_0x, &found, &result.error)) {
      result.error = from_0x.string() + ": " + result.error;
      return result;
    }
    if (found) {
      const ConfigText old = ReadConfigText(from_0x);
      if (!old) {
        result.error = old.error;
        return result;
      }
      contents = old.text;
      result.imported = true;
    }
  }

  std::filesystem::path parent = config_file.parent_path();
  if (parent.empty()) {
    parent = ".";
  }
  std::error_code filesystem_error;
  const bool parent_created =
      std::filesystem::create_directories(parent, filesystem_error);
  if (filesystem_error) {
    result.error = "cannot create configuration directory " + parent.string() +
                   ": " + filesystem_error.message();
    return result;
  }
  if (parent_created) {
    const int parent_directory =
        open(parent.c_str(), O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW);
    if (parent_directory < 0 || fchmod(parent_directory, S_IRWXU) != 0) {
      const int operation_error = errno;
      if (parent_directory >= 0) {
        (void)close(parent_directory);
      }
      result.error = ErrnoMessage("cannot secure configuration directory", operation_error);
      return result;
    }
    if (close(parent_directory) != 0) {
      result.error = ErrnoMessage("cannot close configuration directory", errno);
      return result;
    }
  }

  const std::filesystem::path temporary = runtime::WritePrivateTemporary(config_file, contents, &result.error);
  if (temporary.empty()) return result;

  // link() rather than rename() so a file another process created first wins.
  if (link(temporary.c_str(), config_file.c_str()) != 0) {
    const int publish_error = errno;
    (void)unlink(temporary.c_str());
    if (publish_error == EEXIST) {
      bool raced_entry_exists = false;
      if (!InspectExistingConfig(config_file, &raced_entry_exists,
                                 &result.error)) {
        return result;
      }
      if (!raced_entry_exists) {
        result.error = "runtime configuration disappeared during creation";
      }
      return result;
    }
    result.error = ErrnoMessage("cannot publish first-run configuration", publish_error);
    return result;
  }
  result.created = true;
  // config.yaml is in place; a leftover hidden link only costs its name.
  if (unlink(temporary.c_str()) != 0) {
    result.warning = ErrnoMessage("cannot remove " + temporary.string(), errno);
  }
  return result;
}

}  // namespace nightcap::config
