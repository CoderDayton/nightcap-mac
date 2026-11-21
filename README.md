<div align="center">
  <img src="packaging/io.github.CoderDayton.nightcap-next.svg" alt="Nightcap logo" width="128">
  <h1 style="margin-top: 5px;">
    Nightcap
    <br>
    <a href="LICENSE"><img src="https://img.shields.io/badge/license-GPL--3.0--or--later-blue.svg" alt="License"></a>
    <a href="https://discord.gg/DbAUG9hBFU"><img alt="Discord" src="https://img.shields.io/badge/dynamic/json?url=https%3A%2F%2Fdiscord.com%2Fapi%2Fv10%2Finvites%2FDbAUG9hBFU%3Fwith_counts%3Dtrue&query=%24.approximate_member_count&label=Discord&logo=discord&logoColor=white&color=5865F2&suffix=%20members"></a>
  </h1>
</div>

Nightcap lets you play Roblox on Linux. It runs Roblox's own macOS app on top of
Nightcap's own Darwin compatibility layer, so you get the same game, with no
Wine and no emulator.

It's the successor to [nightcap-android](https://github.com/CoderDayton/nightcap).
This version is still in development and has no release yet.

Nightcap is an independent community project. It is not affiliated with Roblox
Corporation and does not ship the Roblox client; it downloads it from Roblox on
first launch.

## Features

- **Always up to date.** Nightcap downloads Roblox for you and keeps it
  current. If an update goes wrong, it goes back to the last build that worked.
- **Custom assets.** Import sky packs, swap Roblox's fonts for your own, and
  replace textures.
- **FFlag editor.** Roblox's hidden settings in Settings. Each known flag says
  what it does, flags Roblox dropped are marked, flags switch off without being
  deleted, and sets of them save as presets.
- **Fleasion support.** Works with Fleasion's asset proxy, through a proxy or
  the hosts file, and can clear Roblox's asset cache on each launch.
- **Overlays.** Frame rate, ping, and where the server is when you join.
- **Discord.** Show the game you're playing, with a join button for public
  servers.

## Install

There's no release yet, so for now you build it yourself. You'll need a GPU
with Vulkan 1.3 support.

```sh
make build
sudo make install
nightcap
```

The first launch downloads Roblox, which takes a few minutes. The packages you
need to install first are listed in [CONTRIBUTING.md](CONTRIBUTING.md).

## Settings

Open Settings from the app menu, or run:

```sh
nightcap --settings
```

It has six tabs: Game, Look, FFlags, Network, Discord and System. Text and
controls follow your desktop font size.

It edits `~/.config/nightcap/config.yaml`, keeps your comments and layout, and
saves each change at once. It only saves values Nightcap can start with.
Overlay changes apply right away, even in game; the rest apply the next time
Nightcap starts. Roblox's hidden settings (FFlags) have their own tab.

You can also edit the file by hand; [Configuration](docs/CONFIGURATION.md)
lists every key.

## More

- [Configuration](docs/CONFIGURATION.md): every setting and option
- [FFlags](docs/FFLAGS.md): Roblox's hidden settings
- [Privacy](docs/PRIVACY.md): what Nightcap stores and what it connects to

## License

[GPL-3.0-or-later](LICENSE).

## Support

Support Nightcap by giving it a star or with:

<a href='https://ko-fi.com/U7U01WTJF9' target='_blank'><img height='36' style='border:0px;height:36px;' src='https://storage.ko-fi.com/cdn/kofi2.png?v=6' border='0' alt='Buy Me a Coffee at ko-fi.com' /></a>

LTC: `LdABR2ELRYrUESWZWrEk1uNx38gHHMuHUU`
