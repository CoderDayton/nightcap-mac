<div align="center">
  <img src="assets/logo.svg" alt="Nightcap logo" width="128">
  <h1 style="margin-top: 5px;">
    Nightcap
    <br>
    <a href="https://github.com/CoderDayton/nightcap-mac/actions/workflows/ci.yml"><img src="https://github.com/CoderDayton/nightcap-mac/actions/workflows/ci.yml/badge.svg" alt="CI"></a>
    <a href="LICENSE"><img src="https://img.shields.io/badge/license-GPL--3.0--or--later-blue.svg" alt="License: GPL-3.0-or-later"></a>
    <a href="https://github.com/CoderDayton/nightcap-mac/stargazers"><img src="https://img.shields.io/github/stars/CoderDayton/nightcap-mac?style=flat&logo=github" alt="Stars"></a>
    <a href="https://discord.gg/DbAUG9hBFU"><img alt="Discord" src="https://img.shields.io/badge/dynamic/json?url=https%3A%2F%2Fdiscord.com%2Fapi%2Fv10%2Finvites%2FDbAUG9hBFU%3Fwith_counts%3Dtrue&query=%24.approximate_member_count&label=Discord&logo=discord&logoColor=white&color=5865F2&suffix=%20members"></a>
  </h1>
</div>

<p align="center">
  <a href="docs/CONFIGURATION.md">Configuration</a> ·
  <a href="docs/FFLAGS.md">FFlags</a> ·
  <a href="docs/STUDIO.md">Studio</a> ·
  <a href="docs/VR.md">VR</a> ·
  <a href="docs/PRIVACY.md">Privacy</a> ·
  <a href="CONTRIBUTING.md">Contributing</a> ·
  <a href="https://discord.gg/DbAUG9hBFU">Discord</a>
</p>

Nightcap is a Mach-O loader and Darwin compatibility layer. It runs the x86-64
build of Roblox's RobloxPlayer.app directly on Linux and draws its Metal
graphics with Vulkan. You get the full macOS desktop client, without emulation.

This is the Mac edition of Nightcap. The
[Android edition](https://github.com/CoderDayton/nightcap) runs Roblox's Android
app instead.

Nightcap is an independent community project. It is not affiliated with Roblox
Corporation and does not ship the Roblox client; it downloads it from Roblox on
first launch.

## Two editions

| Edition          | Runs                          | Repo                                                            |
| ---------------- | ----------------------------- | --------------------------------------------------------------- |
| Nightcap Android | Roblox's Android app          | [CoderDayton/nightcap](https://github.com/CoderDayton/nightcap) |
| Nightcap Mac     | Roblox's macOS desktop client | this repo                                                       |

## Highlights

- **Roblox's macOS client.** The same build Mac players run, without
  emulation.
- **Roblox Studio.** Studio's Mac version runs on the same layer as the Player.
  See [Roblox Studio](docs/STUDIO.md).
- **Always up to date.** Nightcap downloads Roblox for you and keeps it
  current, always on Roblox's newest build.
- **Server history.** The launcher keeps the servers you played on and rejoins
  them the way you first joined, private servers included; if a public one has
  shut down you join another. Paste a roblox.com link or place ID to join any game.
- **Upscaling.** SGSR 2 or FSR 3.1 draw the 3D world smaller and rebuild it
  at full size; menus and text stay sharp. Without an upscaler, TAA smooths
  edges, and SA-RCAS sharpening works either way. See
  [Performance](docs/PERFORMANCE.md).
- **Mods.** Swap Roblox's font, cursors and character sounds for your own,
  replace textures, or drop in any file of the client's. Nothing in the
  client is patched or overwritten.
- **FFlag editor.** Each known flag says what it does, dropped flags are
  marked, and sets of flags save as presets.
- **Overlays** for frame rate, ping and the server's location.
- **Discord** shows the game you're playing, with a join button for public
  servers.

## Install

You need Linux on x86-64 and a GPU with Vulkan 1.3. The first launch downloads
Roblox, which takes a few minutes.

### Quick install

```sh
curl -fsSL https://github.com/CoderDayton/nightcap-mac/releases/latest/download/install.sh | bash
```

The script looks at your system and offers what fits it, best first: the AUR on
Arch-based systems, the package on Fedora 44/45 and Ubuntu 26.04, Nix on
NixOS, the Flatpak on SteamOS and Fedora Atomic, and the AppImage everywhere
else. It then asks whether Nightcap should open Roblox's Play buttons on the
website. Downloads are installed only when they match the release's signed
`SHA256SUMS`. Run it again to update.

Options go after `bash -s --`, for example `... | bash -s -- --method flatpak`:
`--method` skips the question, `--version X.Y.Z` installs that release,
`--yes` takes the recommended answers, and `--uninstall` removes Nightcap
(`--purge` also deletes its settings and the Roblox it downloaded).

To install by hand instead, pick the package for your system below, or build it
[from source](#from-source). The signed `SHA256SUMS` on the
[releases page](https://github.com/CoderDayton/nightcap-mac/releases/latest)
covers every file.

### AppImage

Download `Nightcap-Mac-x86_64.AppImage` from the
[latest release](https://github.com/CoderDayton/nightcap-mac/releases/latest),
make it executable, and run it:

```sh
chmod +x Nightcap-Mac-x86_64.AppImage
./Nightcap-Mac-x86_64.AppImage
```

The first run asks to add it to your app menu, where it also opens Roblox
links from the website unless another app already does. Move the AppImage and run it once from its new place
and the entry follows; delete it and the entry goes at the next start of any
Nightcap. Settings > Launcher turns the entry on or off.

### Arch Linux

`nightcap-mac-bin` installs the latest release and `nightcap-mac-git`
builds the current `main` branch. Install one or the other; they replace each
other.

```sh
paru -S nightcap-mac-bin    # or: yay -S nightcap-mac-bin
paru -S nightcap-mac-git    # latest main, built from source
```

Each release also has a pacman package:

```sh
sudo pacman -U nightcap-mac-<version>-1-x86_64.pkg.tar.zst
```

### Ubuntu

The DEB is built for Ubuntu 26.04:

```sh
sudo apt install ./nightcap-mac_<version>-1_amd64.deb
```

### Fedora

There's an RPM for Fedora 44 (`fc44`) and Fedora 45 (`fc45`):

```sh
sudo dnf install ./nightcap-mac-<version>-1.fc45.x86_64.rpm
```

### Flatpak

```sh
flatpak install --user https://coderdayton.github.io/nightcap-mac/nightcap-mac.flatpakref
flatpak run io.github.CoderDayton.nightcap-mac
```

Updates arrive through `flatpak update`. To open Roblox links, the Flatpak
needs your `~/.config/mimeapps.list`; Settings > Launcher shows
the command that shares it. A desktop's own list, such as
`gnome-mimeapps.list`, stays outside the sandbox and is read first.

### Nix

The flake's default package is the latest release's AppImage, so installing
needs no compiling and no extra setup:

```sh
nix profile install github:CoderDayton/nightcap-mac
nightcap
```

To update, run `nix profile upgrade --all`. On NixOS, add
`github:CoderDayton/nightcap-mac` as a flake input and put
`packages.x86_64-linux.nightcap-mac` in `environment.systemPackages`, or use
`overlays.default`, which adds `pkgs.nightcap-mac`.

`nightcap-mac-src` builds from source instead. Releases of it are prebuilt in
the `nightcap-mac` Cachix cache (`cachix use nightcap-mac`); without that, Nix
compiles Nightcap and its libc++.

### From source

```sh
make build
sudo make install
nightcap
```

The packages to install first are listed in [CONTRIBUTING.md](CONTRIBUTING.md).

## Launcher and settings

Nightcap opens to the launcher from the app menu. A Roblox link from the
website skips it and starts the game.

- **Home**: Download Roblox on first start, then the last three servers you
  can rejoin. Rejoin repeats the original join, private servers included.
- **Servers**: up to `launcher.server_history` past servers with their game
  icons, plus a box that joins any game by place ID, roblox.com link or copied
  server link. The ⋯ menu copies a link friends can join with, and puts the game
  on the desktop or in the app menu (not in the Flatpak).
- **Play** sits at the bottom of every page. "Skip
  launcher" opens the game directly from then on, and `launcher.after_play`
  keeps the launcher open, hides it to the tray or closes it once the game
  shows. `launcher.reopen_after_game` brings it back when the game closes.
- **Settings**: nine pages under Roblox, Online and Nightcap. Ctrl+F searches
  every setting and FFlag. Launcher has the switches that make Nightcap the
  app for join links, Studio links and place files.

```sh
nightcap --launcher   # Home
nightcap --settings   # the settings pages
nightcap --play       # the game, without the launcher
```

Settings writes `~/.config/nightcap/config.yaml` as you change things and
keeps your comments and layout. Overlay changes apply at once, even in game;
the rest apply the next time Nightcap starts. To edit the file by hand, see
[Configuration](docs/CONFIGURATION.md) for every key.

## Roblox Studio

Nightcap runs Studio's Mac version on its own macOS layer, the same one that
runs the Player, on Wayland and X11. Switch the launcher to Studio in the
sidebar to download it, open your experiences and place files, and connect AI
tools through MCP.

```sh
nightcap --studio              # Studio, without the launcher
nightcap --studio place.rbxl   # open a place file
```

[Roblox Studio](docs/STUDIO.md) covers setup, MCP, settings and limits.

## If something goes wrong

- The log of the last session is `~/.local/state/nightcap/logs/latest.log`.
- A crash leaves a support bundle in `~/.local/state/nightcap/support/`, with
  folder names and links removed. It's never uploaded. A crash during play
  also opens a dialog with the error and a button to the bundle; one after you
  quit doesn't.
- Ask on [Discord](https://discord.gg/DbAUG9hBFU).

## Docs

- [Configuration](docs/CONFIGURATION.md): every setting, variable and command
- [FFlags](docs/FFLAGS.md): Roblox's hidden settings
- [Roblox Studio](docs/STUDIO.md): installing it, place files, AI tools and settings
- [VR](docs/VR.md): playing in an OpenXR headset (off in this version)
- [Performance](docs/PERFORMANCE.md): what the upscalers cost and gain, and how to measure them
- [Privacy](docs/PRIVACY.md): what Nightcap stores and what it connects to
- [Contributing](CONTRIBUTING.md): building, the code map and code rules

## Support

Support Nightcap by giving it a star or with:

<a href='https://ko-fi.com/U7U01WTJF9' target='_blank'><img height='36' style='border:0px;height:36px;' src='https://storage.ko-fi.com/cdn/kofi2.png?v=6' border='0' alt='Buy Me a Coffee at ko-fi.com' /></a>

LTC: `LdABR2ELRYrUESWZWrEk1uNx38gHHMuHUU`

## License

Copyright (C) 2026-2027 CoderDayton

This project is licensed under the GNU General Public License v3.0 or later. See the [LICENSE](LICENSE) file for details.
