# Roblox Studio

How Nightcap runs Roblox Studio, and where its settings and files are.

Studio's Mac version runs on Nightcap's own macOS layer, the same one that runs the Player. It works on Wayland and
X11.

- [Installing and updating](#installing-and-updating)
- [Opening Studio](#opening-studio)
- [Experiences and place files](#experiences-and-place-files)
- [AI tools (MCP)](#ai-tools-mcp)
- [Settings](#settings)
- [Where things are kept](#where-things-are-kept)
- [Limits](#limits)

## Installing and updating

Switch the launcher to Studio in the sidebar and press Install Studio. Nightcap downloads it from Roblox, apart from
the Player, so either can be installed without the other.

The launcher looks for a newer Studio when it opens and when Studio closes, and installs it while Studio and the game
are both closed. `updates.automatic: false` waits for you to press Download instead. An older Studio still opens.

## Opening Studio

Launch it from the launcher, from its own app menu entry, or with a command:

```sh
nightcap --studio              # Studio, without the launcher
nightcap --studio place.rbxl   # open a place file
```

The app menu entry has a switch on the launcher's Studio side, under Settings > Desktop > App menu and icon. The
Flatpak has no switch.

**Edit** on roblox.com opens that place in Studio. If it opens another app, turn on Settings > Desktop > Links and
files > Open Roblox Studio links with Nightcap.

Studio has its own sign-in, and it runs beside the Player.

**Login via Browser** signs you in through your browser, which then hands the sign-in back to the running Studio. Keep
Studio open until it is done: if it was closed, Nightcap opens it again and asks you to start the sign-in over. If the
browser opens another app, turn on the same switch.

## Experiences and place files

The **Experiences** page lists your experiences, your groups' and your recent place files. The lists need you to be
signed in to Studio, and published experiences open from the launcher only while Studio is closed. Place files open in
a Studio that is already running too.

`.rbxl` and `.rbxlx` files also open from your file manager. Settings > Desktop > Links and files makes Nightcap their
default app.

## AI tools (MCP)

Studio's MCP server lets AI tools read and edit the place you have open.

1. In Studio, turn on "Enable Studio as MCP server" in the Assistant's settings.
2. On the launcher's **MCP** page, press Add beside Claude Code or Codex. They're listed when they're installed. For
   Cursor and other tools that take JSON, press Copy JSON and paste it into the tool's MCP settings.
3. Restart the tool.

The tool starts `nightcap --studio-mcp` by itself, which connects it to the open Studio. Remove on the same page takes
Studio out of the tool again.

## Settings

| Key | Default | What it does |
|---|---|---|
| `studio.frame_rate_limit` | unset | Studio's frame rate cap: `display`, `unlimited` or a positive integer. Unset runs at the screen's rate when it is above 60, unless Studio's own settings hold a cap |
| `studio.mac_title_bar` | `false` | replaces the desktop's frame around Studio with a Mac's close, minimize and zoom buttons in its File menu's row. Drag the empty part of that row to move the window, and double-click it to maximize |
| `studio.title_buttons` | `left` | which side the Mac title bar's buttons are on: `left`, or `right` with close in the corner |
| `updates.automatic` | `true` | installs newer versions of Studio and the Player by itself |

The Player's graphics settings, FFlags and mods don't apply to Studio. [Configuration](CONFIGURATION.md) lists every
key.

## Where things are kept

| Path | What |
|---|---|
| `~/.local/share/nightcap/studio/` | Studio itself, its sign-in and its preferences |
| `~/.cache/nightcap/studio/` | the assets Studio downloads |
| `~/.cache/nightcap/thumbnails/studio/` | pictures and lists for the launcher's Studio pages |
| `~/.local/state/nightcap/studio/logs/latest.log` | the log of the last session |

[Privacy](PRIVACY.md) lists what the launcher asks Roblox for.

## Limits

- Pictures copied in Studio paste into other apps, but pictures from other apps don't paste into Studio.
- Color dialogs open the desktop's color picker, and the color reaches Studio when you press OK.
- On X11, menus have no shadow, and the edge of a view can lag for a moment while you widen it.
