# Changelog

This file lists Nightcap Mac's releases.

## 0.1.0 - unreleased

### Game and graphics

- Runs Roblox's macOS client on Linux through Nightcap's Darwin layer.
- Draws Metal graphics with Vulkan.
- Settings > Graphics picks the GPU to render on (`graphics.gpu`), telling two cards of the same
  model apart. Listing the GPUs keeps no graphics driver loaded in the launcher.
- VR in OpenXR headsets.
- Overlays for frame rate, ping and server location.
- Settings > Game > Input has a Stick deadzone slider, off by default, for controllers that drift.
  The config key is `input.controller_deadzone`.
- Your mic reaches voice chat every 10 ms, evenly, instead of in choppy bursts.
- A terminal that stops reading never stalls the game; the session log keeps all of its output.
- Games see each monitor's size at 96 dpi, so their UI is laid out for the screen you play on.
- Thumbnails are fetched one batch at a time, at most 4 a second (`DFIntBatchThumbnailMaxReqests` 1,
  `DFIntBatchThumbnailJobRunsPerSecond` 4), so paging quickly through images no longer trips Roblox's
  rate limit and leaves them blank. A value in your FFlags still wins.

### Launcher

- A launcher opens from the app menu: Home with Download Roblox and its size on first start and
  the last three servers you can rejoin, Servers with up to 100 past servers, each with its game
  icon and whether it still runs, Rejoin that repeats the original join (private servers included)
  and a box to join any game by ID or roblox.com link.
- Play, Play in VR and "Skip launcher" sit at the bottom of every page. `--play` skips the
  launcher, and `launcher.after_play` keeps it, hides it to the system tray or closes it once the
  game shows. The tray menu opens the launcher, rejoins the last server or stops the game.
  "Reopen when the game closes" brings the launcher back when the game ends, crashes included.
- A status dot beside them is green when Roblox and Nightcap are up to date, orange when an update
  is out and red when the game can't start. When all is current, both versions sit under "Ready to play".
- Servers shows the time you've spent in each game and the city of each server (with Server
  location on). Count play time turns it off, and Servers kept at 0 keeps no history at all.
  Clear history can be undone until the launcher closes.
- The launcher draws its own title bar, so it looks the same on every desktop. "Use the system
  title bar" in Launcher settings brings back your desktop's. Corner rounding and Opacity shape the
  window, and Text size scales it from 80 to 160 percent.
- The launcher is dark grey with a purple accent. "Use your desktop's colors" switches it to your
  desktop's light or dark mode and accent, right away.

### Settings

- Settings pages for Game, Graphics, VR, Visuals, Sounds, Network, Discord, FFlags and System,
  grouped in the launcher's sidebar, with headings inside the longer pages and subsections inside
  the longer cards. Ctrl+F searches every setting and FFlag, with matches marked and the keyboard
  doing the rest.
- FFlag editor with descriptions, dropped-flag marks and presets.
- The running game picks up the stick deadzone, memory limit, sharpening, the VR frame
  rate limit, hand pose, hand tilt and world scale, the window title and Discord's text, images and
  join button as soon as you change them, with no restart.
- Light, dark and system themes, kept in step with the in-game choice.

### Customization

- Custom sky packs, fonts and textures.
- Pick your own Arrow, Pointer and Text cursors (PNG, up to 256×256) in Settings > Visuals, and
  your own Death, Jump, Landing, Footsteps, Falling, Swimming, Getting up and Splash sounds (OGG
  Vorbis, MP3 or WAV, up to 8 MiB) in Settings > Sounds. Files are checked by content, so AAC is
  refused even when renamed to .mp3. System cursor, when on, takes the place of picked cursors.
- A choice of app icons in Settings, outside the Flatpak.

### Online

- Settings > System > Roblox links makes Nightcap the app for `roblox-player:` and `roblox:` links,
  so joining from the website starts the game, and shows which app has them otherwise. The Flatpak
  names the `flatpak override` command that lets it change your default apps, with a copy button.
- Discord presence with a join button for public servers.
- Fleasion support through a proxy or the hosts file.
- Roblox trusts the CA bundle set in Settings, on top of the system CAs, so mitmproxy and similar
  proxies work without Fleasion instead of showing a Connection Error. With Fleasion on, that
  bundle now adds to the system CAs as well rather than replacing them.

### Updates and install

- Downloads and updates Roblox for you, and rolls back to the last working build.
- Updates itself from Settings > System. An AppImage is replaced in place, keeping the old one as
  `<name>.previous`. The Arch, DEB and Fedora RPM packages install through your desktop's password
  prompt. A Flatpak install shows the command that updates it; Nix and AUR installs say how to
  update them. Downloads are checked against a SHA256SUMS signed with the release key built into
  Nightcap.
- AppImage, Arch, DEB, RPM and Flatpak packages, and a Nix flake with prebuilt releases in a
  Cachix cache.
- A one-line install script picks what fits your system, checks the signed release, and asks
  whether Nightcap should open Roblox's Play buttons from the website. `nightcap
  --add-to-app-menu --open-roblox-links` does the same from the command line.
- The AppImage offers to add itself to the app menu on its first run, where it also opens Roblox
  links unless another app already does. The entry follows a moved AppImage, goes away with a
  deleted one or once a Nightcap Mac package is installed, and can be turned off in Settings >
  System.
