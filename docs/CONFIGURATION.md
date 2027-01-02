# Configuration

Every `config.yaml` key, environment variable, command and flag of Nightcap's Mac edition, with the behavior that is not obvious.

- [Rules that apply everywhere](#rules-that-apply-everywhere)
- [Files and folders](#files-and-folders)
- [config.yaml](#configyaml)
- [Mouse and keyboard](#mouse-and-keyboard)
- [Proxies that read TLS](#proxies-that-read-tls)
- [Environment variables](#environment-variables)
- [nightcap](#nightcap)
- [nightcap-updater](#nightcap-updater)
- [Other programs](#other-programs)
- [Build options](#build-options)

## Rules that apply everywhere

- `config.yaml` is created once, with mode 0600, on first start. Nightcap
  never replaces your edits. The launcher's Settings (`nightcap --settings`) writes only
  values the loader accepts and changes only the keys you set, leaving
  comments and layout alone. If the file changed on disk in the meantime,
  Settings re-applies its change on top; it reports a conflict only when the
  same key changed.
- Each key has an environment variable (table below). **The variable wins over
  the file.** An empty variable counts as unset, except for the Discord text
  and image fields, where empty means "hide".
- A bad value is not fatal: it is ignored, a `[nightcap] config:` line says
  why, and the next source (file, then default) applies. Environment booleans
  also accept `1`, `0`, `on` and `off`; the file takes `true` or `false` only.
- These stop the launch: invalid YAML, a root that is not a mapping, a
  duplicate key, a file over 1 MiB, `version` other than `1`, a proxy
  setting that breaks the rules below.
- A symlink as `config.yaml` is refused.
- After loading, Nightcap exports the settings it resolved as `NIGHTCAP_*`
  variables for the session, so helper programs see the same values.
- A running game follows saves to `config.yaml` for `overlay.*`,
  `input.anti_afk`, `input.controller_deadzone`, `performance.memory_limit_mb`, `graphics.sharpness`,
  `vr.frame_rate_limit`, `vr.hand_pose`,
  `vr.hand_pitch`, `vr.world_scale`, `window.title`, `window.close_on_leave` and the Discord text, image,
  join and display keys. It takes only the keys the save changed, so a value set
  by an environment variable stays until the file changes it. The rest, including
  `integrations.discord_rpc.enabled`, `app` and `application_id`, apply at the
  next start. A memory limit below what the game already uses ends it within 0.1 s.
- Keys only Nightcap 0.x reads (the `device` and `compatibility` sections,
  `runtime.roblox_library`, `graphics.backend`, `graphics.texture_compression`,
  `graphics.smooth_texture_loading`, `graphics.small_texture_upscale`,
  `performance.multithreaded_rendering`, `performance.physics_worker_mode`,
  `input.touch_enabled`, `input.raw_mouse`, `input.hardware_cursor`) are
  listed as 0.x-only and skipped; the next Settings save removes them. Other unknown keys are listed as unknown. The
  `updates` section belongs to the updater and is not reported.
- A 0.x `overlay.server_info` of `notice` or `always` turns `overlay.location`
  on when `overlay.location` is not set.

## Files and folders

Each XDG root gets a `nightcap/` folder. `NIGHTCAP_CONFIG_ROOT`,
`NIGHTCAP_DATA_ROOT`, `NIGHTCAP_STATE_ROOT` and `NIGHTCAP_CACHE_ROOT` replace
the whole folder. These and the `XDG_*` variables count only when they are
absolute paths; a relative one is ignored with a log line.

| Path | Holds |
|---|---|
| `~/.config/nightcap/config.yaml` | settings (mode 0600) |
| `~/.config/nightcap/fflags.json` | your FFlag overrides ([FFLAGS.md](FFLAGS.md)) |
| `~/.config/nightcap/fflags-presets.json` | the FFlag editor's named presets |
| `~/.config/mocktail/config.yaml` | Nightcap 0.x's config, never written. On first start it is checked and copied with its 0.x-only keys commented out; a symlink, unreadable, invalid or over-1 MiB file is skipped with a warning |
| `~/.local/share/nightcap/payloads/`, `current.json`, `quarantine/`, `update.json` | installed clients and updater state |
| `~/.local/share/nightcap/mods/files/` | your own files, laid out like the client's `Resources` folder, read in place of Roblox's (`NIGHTCAP_ASSET_OVERLAY_DIR`) |
| `~/.local/share/nightcap/mods/font/` | the font picked in Settings |
| `~/.local/share/nightcap/mods/pickers/<slot>/` | the cursor or character sound picked in Settings for that slot; read in place of Roblox's file at launch, never copied into the client |
| `~/.local/share/nightcap/mods/textures/` | texture overrides (`NIGHTCAP_TEXTURE_OVERRIDE_DIR`); when it holds one at launch, added, edited and removed files apply during play. A new size applies to textures loaded after it is added. Two minutes in, and after each change, the log says why each unused file shows nowhere |
| `~/.local/share/nightcap/auth/`, `keychain`, `webview/` | sign-in cookies, keychain items, the web view's storage |
| `~/.local/state/nightcap/logs/latest.log`, `logs/sessions/` | session logs; the newest 20 are kept, each capped at 64 MiB |
| `~/.local/state/nightcap/logs/update-canary/` | logs of the last 10 test launches |
| `~/.local/state/nightcap/support/` | support bundles (newest 5) |
| `~/.local/state/nightcap/window-state.json`, `ClientAppSettings.json` | saved window geometry; the merged FFlags handed to the client |
| `~/.local/state/nightcap/overlay.json` | where you put each overlay, its size and opacity, and which of frame rate and ping were last on (mode 0600) |
| `~/.local/state/nightcap/servers.json` | the servers you played on, newest first, for Home and Servers, with how you joined each and a private server's link or access code so Rejoin can repeat the join, and the server's location when Server location found it (mode 0600; `launcher.server_history` entries) |
| `~/.local/state/nightcap/play_time.json` | time in game per place and when it was last played, for Servers (mode 0600; the 500 most recently played places; `launcher.play_time`) |
| `~/.local/state/nightcap/app-menu-asked` | written once the AppImage has asked about the app menu, so it asks only once |
| `~/.cache/nightcap/` | update downloads, `ca-bundle/cacert.pem` (the CAs handed to Roblox), `font_overlay/` (the client fonts made for your font, rebuilt only when the font or the client changes), `geo.json` (server locations), `player/` (the assets Roblox downloads; the client's `TMPDIR`), `studio/` (the same for Roblox Studio, with the index of its assets) |
| `~/Library/Roblox`, `~/Library/Logs/Roblox` | the client's own data and logs, under your real `$HOME` |

## config.yaml

Dotted names are nested keys. Defaults are what a missing key means.

| Key | Default | Environment variable | Notes |
|---|---|---|---|
| `version` | `1` | | only `1` is accepted |
| `runtime.headless` | `false` | `NIGHTCAP_HEADLESS` | no window; the client stops at its OpenGL check |
| `runtime.app_menu_entry` | `false` | `NIGHTCAP_APP_MENU_ENTRY` | AppImage only: add `~/.local/share/applications/io.github.CoderDayton.nightcap-mac.appimage.desktop`, which opens this AppImage and Roblox links. The first AppImage run without a package installed asks, once. Applied at each AppImage start, so the entry follows a moved AppImage; `false` removes it. Roblox links open it only when no other app is their default (it adds itself to `~/.config/mimeapps.list` and takes itself out again on removal). Left out while a package's own Nightcap Mac entry is installed. An entry whose AppImage is gone is removed by any Nightcap start. Nightcap Studio's own entry, which also opens `.rbxl` and `.rbxlx` files, has a switch on the Studio side under Settings > Launcher, for every install but the Flatpak; off marks the entry `Hidden=true` in `~/.local/share/applications` |
| `launcher.open_game_directly` | `false` | `NIGHTCAP_OPEN_GAME_DIRECTLY` | plain `nightcap` starts Roblox instead of opening the launcher ("Skip launcher" in the launcher) |
| `launcher.after_play` | `keep` | `NIGHTCAP_AFTER_PLAY` | what the launcher does once the game window shows: `keep`, `minimize` or `close`. While Roblox Studio downloads, `close` minimizes instead. `minimize` hides it to the system tray, and closing the window during a game hides it there again (Close Launcher and Ctrl+Q quit); without a tray (GNOME without the AppIndicator extension) it minimizes. The tray icon is there whenever the launcher runs, with Open Launcher, Show Server Location (in a game, with the server location overlay on), Copy Server Link, Rejoin Last Server (once the game is closed), Close Game and Close Launcher |
| `launcher.reopen_after_game` | `false` | `NIGHTCAP_REOPEN_AFTER_GAME` | with `launcher.after_play` `minimize` or `close`, bring the launcher back once the game closes, after a crash too. The game's instance lock is read every 0.5 s and must stay free for 2 s, so a restart doesn't count. After `close`, a `nightcap_launcher --after-game` process (about 4 MB of its own memory) waits in its place |
| `launcher.server_history` | `20` | `NIGHTCAP_SERVER_HISTORY` | servers kept in `servers.json`, 0 to 100 (0 keeps none, and no play time either: the launcher empties `servers.json` and `play_time.json`); Home shows the newest 3 that Rejoin can reach and that aren't closed |
| `launcher.check_servers` | `true` | `NIGHTCAP_CHECK_SERVERS` | before Rejoin, ask Roblox's join service whether the public server is still running, with your sign-in, and join another server of the game if it has shut down or the question goes unanswered. A full server is joined and queued for. Game names are looked up either way |
| `launcher.play_time` | `true` | `NIGHTCAP_PLAY_TIME` | add up the time in game per place in `play_time.json` (the 500 most recently played places), shown on Servers. Off while `launcher.server_history` is 0. Read when the game starts. Clear history on Servers empties it too |
| `launcher.system_title_bar` | `false` | `NIGHTCAP_SYSTEM_TITLE_BAR` | `true` gives the launcher your desktop's title bar. Otherwise it draws its own over the page area (drag to move, double-click to maximize, right-click for the desktop's window menu, or Minimize, Maximize and Close where it has none) with resize edges. Applies at once; the window shows again to switch |
| `launcher.corner_radius` | `7` | `NIGHTCAP_CORNER_RADIUS` | round the launcher window's corners, 0 to 20 pixels. Only with Nightcap's title bar, and not while maximized |
| `launcher.window_opacity` | `100` | `NIGHTCAP_WINDOW_OPACITY` | how solid the launcher's backgrounds are, 50 to 100 percent, or down to 20 with Glass (`launcher.blur_desktop`) on; a lower value counts as 50 while Glass is off. Text, icons and buttons stay solid. Shows the desktop through without blur unless Glass is on |
| `launcher.text_size` | `100` | `NIGHTCAP_TEXT_SIZE` | the launcher's text and controls, 80 to 160 percent. 100 is the launcher's normal size, which already grows with a desktop font above 10 pt |
| `launcher.background` | `none` | `NIGHTCAP_LAUNCHER_BACKGROUND` | what lies under the launcher's own background: `none`, `picture` or `scene`. Cards let a little of it show through |
| `launcher.background_scene` | `moonrise` | `NIGHTCAP_LAUNCHER_BACKGROUND_SCENE` | the built-in animated scene for `scene`: `moonrise`, `abyss`, `hanami`, `suminagashi`, `rain`, `fireflies`, `aurora`, `starlight`, `skyline` or `lanterns`. Drawn on the graphics card at half the window's resolution (`starlight` in full), up to 30 frames a second, only while the launcher is on screen and the game isn't running. Needs the GPU renderer (`launcher.renderer`) and a build with Qt ShaderTools |
| `launcher.background_file` | none | `NIGHTCAP_LAUNCHER_BACKGROUND_FILE` | the picture, as an absolute path: PNG, JPEG or WebP, or an animated GIF or WebP. Up to 64 MB; animation frames up to 4096 pixels across. An animation plays at up to 30 frames a second, only while the launcher is on screen and the game isn't running; otherwise it holds its frame. If its frames keep taking too long to draw, it stops on one and Appearance says so. A file that can't be shown leaves the plain background, and Appearance says why |
| `launcher.background_fit` | `fill` | `NIGHTCAP_LAUNCHER_BACKGROUND_FIT` | `fill` covers the page area and crops the picture; `fit` shows all of it |
| `launcher.background_dim` | `70` | `NIGHTCAP_LAUNCHER_BACKGROUND_DIM` | how strongly the launcher's own background (pages, sidebar and dock, each in its own shade) covers the picture or scene, 0 to 95 percent |
| `launcher.background_blur` | `0` | `NIGHTCAP_LAUNCHER_BACKGROUND_BLUR` | blurs the picture, 0 to 40 pixels |
| `launcher.renderer` | `auto` | `NIGHTCAP_LAUNCHER_RENDERER` | how the launcher draws: `cpu`, `gpu`, or `auto`, which uses the GPU only for a scene background. The CPU keeps the launcher's memory low. Choosing a scene while the launcher draws on the CPU reopens it on the GPU; other changes take effect the next time it opens |
| `launcher.blur_desktop` | `false` | `NIGHTCAP_LAUNCHER_BLUR_DESKTOP` | Glass: `true` asks the desktop to blur what shows through the window while `launcher.window_opacity` is below 100. Works on desktops that support the `ext-background-effect-v1` Wayland protocol, such as KDE Plasma 6.7 or later, GNOME 51 or later, Hyprland, niri and COSMIC, and on older Plasma through KWindowSystem; elsewhere the switch isn't shown. Turning the desktop's blur on or off shows or hides the switch the next time the launcher comes to the front |
| `launcher.accent` | empty | `NIGHTCAP_LAUNCHER_ACCENT` | the launcher's accent as `#rrggbb`, over the palette's own: Play, the current page, switches and sliders. Text on it turns dark or light, whichever reads better. Empty keeps the palette's accent. An accent or theme picked in the launcher replaces `NIGHTCAP_LAUNCHER_ACCENT`'s until the launcher closes |
| `launcher.desktop_colors` | `false` | `NIGHTCAP_DESKTOP_COLORS` | `false` gives the launcher Nightcap's dark grey and purple. `true` follows your desktop's light or dark mode and accent instead |
| `auth.keyring` | `false` | `NIGHTCAP_KEYRING` | `true` keeps the sign-in and keychain items in the desktop keyring when a Secret Service (GNOME Keyring, KWallet, KeePassXC) is running; otherwise, or with `false`, they stay in a private file. Needs a build that found libsecret. A keyring locked at start shows its unlock prompt, which waits up to 2 minutes; left locked, Nightcap says so, starts signed out and doesn't ask again until the next start. With `false`, a sign-in still in the keyring moves into the file at the next start if the keyring is unlocked, with no prompt; a locked one is left there and you sign in again. Keychain items aren't moved; Roblox writes them again. The old `auth.use_libsecret` is ignored |
| `appearance.theme` | `roblox` | `NIGHTCAP_THEME` | `system`, `light` or `dark`: Roblox's theme. Kept in step with the in-game choice: at launch, a theme picked in game since the last launch replaces this value, and a value changed here is saved into the game. `system` follows your desktop's light or dark style. `roblox` takes the in-game choice at the next launch |
| `graphics.frame_rate_limit` | unset | `NIGHTCAP_FRAME_RATE_LIMIT` | `display`, `unlimited`, `vrr`, a positive integer, or `-1`/unset to leave it to Roblox. Nightcap writes fixed caps, `unlimited`, for `display` the primary screen's refresh rate, and for `vrr` 3 below it, to the Mac client's `GlobalBasicSettings_13.xml` as `FramerateCap`, each time it starts. Display synchronization can impose a lower cap. `vrr` also presents with `fifo` whatever `graphics.present_mode` and `graphics.vsync` say, and does nothing if no connected screen supports variable refresh. Adaptive sync itself is turned on in your desktop's display settings. |
| `graphics.vsync` | `off` | `NIGHTCAP_VSYNC` | `on` or `off`. `on` stops tearing and caps the frame rate at your monitor's refresh rate. Used only while `present_mode` is `auto`. An old `auto` is ignored |
| `graphics.present_mode` | `auto` | `NIGHTCAP_PRESENT_MODE` | how frames reach the screen. `auto` follows `vsync`; `fifo` waits for the display, capped at its refresh rate; `mailbox` shows the newest frame without tearing; `immediate` shows each frame at once and can tear. Anything but `auto` overrides `vsync`, and Settings greys VSync out. A mode the driver lacks falls back, with one log line naming both. Under OpenGL, `mailbox` runs as `fifo` |
| `graphics.upscaler` | `off` | `NIGHTCAP_UPSCALER` | `off`, `sgsr2` or `fsr3`. Both draw the 3D world at `graphics.render_scale` and rebuild detail from earlier frames; menus and text stay at full size. `sgsr2` is Snapdragon Game Super Resolution 2: two passes, the cheaper. `fsr3` is AMD FidelityFX Super Resolution 3.1's upscaler: eight passes, steadier on thin detail and moving edges, at more GPU time and memory; [Performance](PERFORMANCE.md) has measured numbers. Both need Metal and Roblox 0.747 or later. When the upscaler cannot run (under OpenGL, on an older client, or when it has not taken over a few seconds into a game) the 3D world is drawn at full size for the session, and the log says why |
| `graphics.render_scale` | `67` | `NIGHTCAP_RENDER_SCALE` | `50` to `100`: the percentage of the window's width and height the 3D world is drawn at with an upscaler on. Unused while `graphics.upscaler` is `off` |
| `graphics.sharpness` | `0` | `NIGHTCAP_SHARPNESS` | `20` to `100`, or `0` for off: how strongly the 3D world is sharpened, as a percentage of full strength; `1` to `19` count as `20`. An upscaler or `graphics.anti_aliasing` keeps sharpening on, at `80` when this is `0`. Without either, it sharpens the world at full size and costs one full-screen pass. The sharpener is SA-RCAS (Structure-Adaptive Robust Contrast-Adaptive Sharpening), built on FSR's RCAS: it sharpens mostly brightness, barely touches flat areas, sharpens grainy ones up to half as much, and limits each pixel's change so edges don't clip. Higher values can outline edges. Menus and text are never sharpened. Needs Metal |
| `graphics.anti_aliasing` | `off` | `NIGHTCAP_ANTI_ALIASING` | `off`, `smaa` or `taa`: smooth the 3D world's jagged edges at full size while `graphics.upscaler` is `off` (an upscaler anti-aliases already). `smaa` is SMAA 1x ([SMAA-ACE](https://github.com/xHybred/SMAA-ACE), MIT): it finds edges in the current frame and blends along them, with no history. For `taa`, the scene is jittered by a fraction of a pixel each frame, over 8 positions, and the frames are blended where the camera's motion says they line up. TAA is one pass: the 4 neighbours bound the history, which holds up to 32 frames where nothing moves and 6 where something does; about 0.4 ms a frame at 3440×1360 on an RTX 4090, and [Performance](PERFORMANCE.md#anti-aliasing) has more. `graphics.sharpness` applies too. Needs Metal |
| `graphics.bloom` | `100` | `NIGHTCAP_BLOOM` | `0` to `100`: the glow around bright and neon parts, as a percentage of the intensity each game gives its `BloomEffect`. `0` turns bloom off. Nightcap scales the intensity in the client's bloom pass, so the glow keeps its size and threshold, and the GPU does no extra work. The bloom shaders are found in the client's own shader pack at start; when they aren't there, the log says so and bloom stays as the game sets it. Needs Metal |
| `graphics.bloom_threshold` | `0` | `NIGHTCAP_BLOOM_THRESHOLD` | `0` to `400`: only parts brighter than this percentage of white glow, so pale floors and walls stop glowing while neon and lights keep it. `0` keeps each game's own threshold, and a game whose threshold is higher keeps its own. The bloom pass compares the brightest of a pixel's red, green and blue, before tone mapping, so values above `100` leave only lights and neon. Needs Metal |
| `graphics.gpu` | `auto` | `NIGHTCAP_VULKAN_DEVICE` | the GPU Metal renders on. `auto` takes a discrete GPU before an integrated one. Settings saves `<name>@<id>`, the id being the GPU's Vulkan device UUID, so two GPUs of the same model stay apart; Settings labels them by PCI slot. When no GPU has both, the first with that name is used, so a card swapped for the same model keeps working. A name alone also works: the GPU with that exact name, else the first whose name contains the text. A GPU that isn't found or can't run Nightcap falls back to `auto` and says so in the log. CPU renderers such as llvmpipe aren't GPUs here: Settings doesn't list them and a name never picks one; `auto` uses one only when there's nothing else and the renderer is set to `metal`. OpenGL (`NIGHTCAP_METAL=0`) and VR, which renders on the headset's GPU, don't use it |
| `graphics.renderer` | `auto` | `NIGHTCAP_RENDERER` | `auto`, `metal` or `opengl`. `metal` draws with Metal on Vulkan, `opengl` with OpenGL. `auto` uses Metal unless `FFlagDebugGraphicsPreferOpenGL` is on in `fflags.json`, or no GPU has Vulkan 1.3 (a CPU renderer such as llvmpipe doesn't count); then it uses OpenGL and says why in the log. `NIGHTCAP_METAL` and `--graphics` win over it. Applies the next time the game starts |
| `assets.overlay` | `true` | `NIGHTCAP_ASSET_OVERLAY` | use the files in `mods/files/` |
| `assets.texture_overrides` | `true` | `NIGHTCAP_TEXTURE_OVERRIDES` | use the PNGs in the textures folder; needs libpng |
| `performance.memory_limit_mb` | `0` | `NIGHTCAP_MEMORY_LIMIT_MB` | hard RSS plus swap cap for the Nightcap process, which the client runs in, in MiB; `0` is off |
| `performance.gamemode` | `auto` | `NIGHTCAP_GAMEMODE` | `auto` or `off`. If GameMode would pin Nightcap to some CPUs, `auto` releases it; set `pin_cores=no` in `~/.config/gamemode.ini` to keep it |
| `performance.mangohud` | `false` | `MANGOHUD` | MangoHud's Vulkan layer only; under OpenGL launch with `mangohud` |
| `performance.encode_thread` | `auto` | `NIGHTCAP_ENCODE_THREAD` | `auto`, `on` or `off`. On, the client's Metal calls are written to a list and turned into Vulkan on a second thread, which takes that work off Roblox's main thread. `auto` turns it on with 4 or more CPU threads. Errors in a draw are then logged after the call instead of at it |
| `performance.cpu_cores` | `0` | `NIGHTCAP_CPU_CORES` | how many CPU threads the game may run on, 1 to 1024; `0` is all. Nightcap takes one thread on each of the fastest cores first, then their second threads, and moves every thread of the game onto that set before the client starts. Roblox is told the same count (`hw.ncpu`, `hw.logicalcpu`, `sysconf`, `NSProcessInfo`, `host_processor_info`), so it starts no more workers than it has threads. With a limit, `performance.encode_thread`'s `auto` counts the limited threads. Applies the next time the game starts |
| `audio.output_device` | `default` | `NIGHTCAP_AUDIO_OUTPUT_DEVICE` | an exact SDL device name printed at startup |
| `audio.input_device` | `default` | `NIGHTCAP_AUDIO_INPUT_DEVICE` | a device name, `id:<number>` (may change between boots), or `disabled` to leave no microphone |
| `input.system_cursor` | `false` | `NIGHTCAP_SYSTEM_CURSOR` | desktop arrow, hand and text cursors in place of Roblox's, and of cursors picked in Settings. A picked shift lock cursor stays |
| `input.anti_afk` | `false` | `NIGHTCAP_ANTI_AFK` | taps Scroll Lock after 10 minutes without input, so Roblox doesn't kick you after 20 idle minutes |
| `input.controller_deadzone` | `0` | `NIGHTCAP_CONTROLLER_DEADZONE` | 0 to 50 percent of a stick's travel ignored before it moves, with the rest scaled to the full range. 0 is off. Roblox's own deadzone still applies on top |
| `overlay.location` | `false` | `NIGHTCAP_OVERLAY_LOCATION` | popup with the server's location after each join. Looks the server up in Nightcap's measured [server list](https://gist.github.com/CoderDayton/74581a0fcf4ef7c20823161e1d7a43ef), downloaded daily to `nightcap-server-locations.json`, then the community [server list](https://github.com/Maneetbal/roblox-server-locations), downloaded weekly to `server-locations.json`, else queries `ipinfo.io`; both go through the configured proxy. Places are cut to 48 characters, and `ipinfo.io` answers are cached by /24 network (/48 for IPv6) for 7 days in `geo.json` |
| `overlay.location_flag` | `false` | `NIGHTCAP_OVERLAY_LOCATION_FLAG` | the country's flag in that popup in place of its code, from Roblox's emoji font. The code stays where there is no flag |
| `overlay.location_offset` | `12` | `NIGHTCAP_OVERLAY_LOCATION_OFFSET` | 0 to 200 pixels from the top |
| `overlay.fps`, `overlay.ping` | `false` | `NIGHTCAP_OVERLAY_FPS`, `NIGHTCAP_OVERLAY_PING` | on-screen readouts, under Metal and OpenGL. Ping times one STUN request a second to the Roblox STUN server in the game server's datacentre (`.65` to `.79` of its /24, UDP 3478); where there is none, no ping is shown |
| `overlay.position` | `bottom_left` | `NIGHTCAP_OVERLAY_POSITION` | `top_center`, `top_right`, `bottom_left`, `bottom_center`, `bottom_right` |
| `overlay.update_interval_ms` | `500` | `NIGHTCAP_OVERLAY_UPDATE_INTERVAL_MS` | how often the frame rate and ping change: `250`, `500`, `1000`, `2000` or `4000` ms |
| `overlay.edit_key` | `f8` | `NIGHTCAP_OVERLAY_EDIT_KEY` | opens edit mode, where overlays are turned on and off, moved, resized (50% to 250%) and made more or less see-through. `off`, or any key but Esc: `a`, `5`, `f8`, `page_up`, `keypad_1`, `left_ctrl`, `right_alt`, `mouse_middle`, `mouse_4`, `mouse_5`. The launcher's Overlays page sets it by pressing it. Keys go by their place on a US keyboard, and the key or button no longer reaches Roblox. One that is off is an empty outline: a click turns it on, and the switch on its card turns it off. That and the choices on the keys and mouse card are saved to `config.yaml`. Dragged overlays snap to the screen and to each other, or to a grid while Shift is held. The key, Esc or the X in the corner closes it. Keys other than the function keys and mouse buttons do nothing while a text box has the keyboard. A new `overlay.position` or `overlay.location_offset` puts that overlay back |
| `overlay.keys` | `false` | `NIGHTCAP_OVERLAY_KEYS` | the keys and mouse buttons you press, on screen while you are in a game. Nothing lights up while a text box has the keyboard. Letters follow the keyboard layout. It starts at the bottom left. Frame rate and ping set to the bottom left start at the bottom right while it is on |
| `overlay.keys_style` | `keycaps` | `NIGHTCAP_OVERLAY_KEYS_STYLE` | `keycaps`, `outline` (see-through until pressed) or `pill` (one row) |
| `overlay.keys_preset` | `action` | `NIGHTCAP_OVERLAY_KEYS_PRESET` | `movement` is WASD and Space; `action` adds Q, E, Shift and Ctrl; `full` adds 1 to 4, Tab, R and F |
| `overlay.keys_mouse` | `movement` | `NIGHTCAP_OVERLAY_KEYS_MOUSE` | `off`, `clicks` (left, right and the wheel), or `movement`, which also shows a dot that goes the way the mouse moves |
| `overlay.keys_device` | `auto` | `NIGHTCAP_OVERLAY_KEYS_DEVICE` | `auto` shows whichever you used last, `keys` the keyboard and mouse, `controller` your controller. With a controller, `pill` shows only its buttons |
| `overlay.keys_controller` | `auto` | `NIGHTCAP_OVERLAY_KEYS_CONTROLLER` | which controller is drawn: `xbox`, `playstation`, or `auto` for the one you use. On `auto`, other makes get the Xbox picture |
| `window.width`, `window.height` | `1280`, `720` | `NIGHTCAP_WIN_WIDTH`, `NIGHTCAP_WIN_HEIGHT` | starting size in desktop units; the saved size wins afterwards |
| `window.title` | `Roblox` | `NIGHTCAP_WIN_TITLE` | not empty |
| `window.high_dpi` | `false` | `NIGHTCAP_WIN_HIGH_DPI` | render at physical pixel density |
| `window.close_on_leave` | `false` | `NIGHTCAP_CLOSE_ON_LEAVE` | close Roblox when you leave a game instead of going back to Roblox's home. Leaving is read from the client log; a teleport to another place doesn't count |
| `network.use_system_proxy` | `false` | `NIGHTCAP_USE_SYSTEM_PROXY` | follow the desktop's HTTP or SOCKS5 proxy (looked up through GIO, gives up after 3 s). Cannot combine with a fixed proxy |
| `network.proxy_host`, `proxy_port` | unset | `NIGHTCAP_HTTP_PROXY_HOST`, `NIGHTCAP_HTTP_PROXY_PORT` | set together; host has no scheme; port 1 to 65535 |
| `network.proxy_scheme` | `http` | `NIGHTCAP_HTTP_PROXY_SCHEME` | `http` or `socks5`; needs a host |
| `network.proxy_username`, `proxy_password` | unset | `NIGHTCAP_HTTP_PROXY_USERNAME`, `NIGHTCAP_HTTP_PROXY_PASSWORD` | set together, username not empty, fixed proxy required. Stored as plain text |
| `network.ca_bundle` | unset | `NIGHTCAP_CA_BUNDLE` | absolute path to a PEM file of extra CAs; see [Proxies that read TLS](#proxies-that-read-tls) |
| `integrations.discord_rpc.enabled` | **`true`** | `NIGHTCAP_DISCORD_RPC_ENABLED` | presence through Discord Desktop's local socket; no Discord sign-in |
| `integrations.discord_rpc.show_place_name`, `show_elapsed_time` | `true` | `NIGHTCAP_DISCORD_RPC_SHOW_PLACE_NAME`, `..._SHOW_ELAPSED_TIME` | |
| `integrations.discord_rpc.game_status` | `true` | `NIGHTCAP_DISCORD_RPC_GAME_STATUS` | a game that prints `[BloxstrapRPC]` SetRichPresence messages sets its own text, times and images while you play it; `<reset>` brings Nightcap's back. Ignored while `show_place_name` is off |
| `integrations.discord_rpc.app` | `nightcap` | `NIGHTCAP_DISCORD_APP` | `nightcap` (the bundled app) or `roblox` (Roblox's own Discord app, which has no asset keys, so only image URLs show) |
| `integrations.discord_rpc.application_id` | none | `NIGHTCAP_DISCORD_APPLICATION_ID` | 17 to 20 digits; your own app, which replaces `app` |
| `integrations.discord_rpc.join.enabled` | `true` | `NIGHTCAP_DISCORD_RPC_JOIN_ENABLED` | join button; needs a public join seen in the log |
| `integrations.discord_rpc.join.public_servers_only` | `true` | `NIGHTCAP_DISCORD_RPC_PUBLIC_SERVERS_ONLY` | never expose private or reserved joins |
| `integrations.discord_rpc.join.button_label` | `Join Server` | `NIGHTCAP_DISCORD_RPC_JOIN_BUTTON_LABEL` | up to 32 characters |
| `integrations.discord_rpc.text.{browsing,joining,playing,unknown_place}` | English text | `NIGHTCAP_DISCORD_RPC_TEXT_*` | up to 128 characters; `{place_name}`, `{creator_name}`, `{place_icon}` expand. A line expanding an empty placeholder is left out |
| `integrations.discord_rpc.text.{title,state}` | `Roblox`, `by {creator_name}` | `NIGHTCAP_DISCORD_RPC_TEXT_TITLE`, `..._STATE` | may be `""` |
| `integrations.discord_rpc.images.{large,large_text,small,small_text}` | `{place_icon}`, `{place_name}`, `roblox_small`, `Roblox` | `NIGHTCAP_DISCORD_RPC_IMAGE_*` | an `https://` URL or an asset key; `large: ""` hides both images |
| `updates.automatic` | `true` | | the launcher installs a newer Roblox when it opens, and once the game closes if it is running. On Studio's side it waits until you switch to the Player's, unless a game link needs it. One that comes out during a game waits for Download, unless the installed build can no longer join games. The first install always waits for Download. `false` waits for Download, even when Roblox is too old to join games. Either way the launcher checks. An installed Roblox Studio updates the same way. Its update starts only while Studio and the game are closed, and goes on if you press Play during it. Studio is never too old to open |
| `updates.nightcap_automatic` | `true` | | the launcher installs a newer Nightcap AppImage when it opens. Packages ask for a password, so they wait for Update; the Flatpak, Nix and distribution packages update through their package manager |
| `vr.mode` | `off` | `NIGHTCAP_VR` | `off`, `on` or `auto`: play in an OpenXR headset. The `vr.*` keys are described in [VR](VR.md#settings) |
| `vr.runtime` | `auto` | `NIGHTCAP_VR_RUNTIME` | `auto`, `steamvr`, `monado`, `wivrn` or a runtime manifest path |
| `vr.render_scale` | `100` | `NIGHTCAP_VR_RENDER_SCALE` | percent of the runtime's recommended eye size, 25 to 200 |
| `vr.frame_rate_limit` | unset | `NIGHTCAP_VR_FRAME_RATE_LIMIT` | a positive integer caps headset frames; otherwise the headset paces them |
| `vr.hand_pose` | `aim` | `NIGHTCAP_VR_HAND_POSE` | `aim` or `grip` |
| `vr.hand_pitch` | `0` | `NIGHTCAP_VR_HAND_PITCH` | degrees added to Roblox's hand tilt, -90 to 90 |
| `vr.world_scale` | `100` | `NIGHTCAP_VR_WORLD_SCALE` | percent, 25 to 400 |
| `vr.srgb` | `auto` | `NIGHTCAP_VR_SRGB` | `auto`, `on` or `off`: sRGB eye images |
| `vr.spatial_toolbar` | `true` | `NIGHTCAP_VR_SPATIAL_TOOLBAR` | Roblox's floating VR toolbar flags, unless `fflags.json` sets them |
| `studio.frame_rate_limit` | unset | `NIGHTCAP_STUDIO_FRAME_RATE_LIMIT` | Studio's own cap: `display`, `unlimited` or a positive integer. Unset runs at the screen's rate when it is above 60, unless Studio's settings hold a cap |
| `studio.mac_title_bar` | `false` | `NIGHTCAP_STUDIO_MAC_TITLE_BAR` | replaces the desktop's frame around Studio with a Mac's close, minimize and zoom buttons in its File menu's row. Drag the empty part of that row to move the window, and double-click it to maximize |
| `studio.title_buttons` | `left` | `NIGHTCAP_STUDIO_TITLE_BUTTONS` | which side the Mac title bar's buttons are on: `left`, or `right` with close in the corner |

Text fields reject control bytes. `launch_after_update` under `updates` is
accepted and ignored; `testing_latest_only` is ignored with a warning; any
`updates.source` other than `roblox` is ignored with a warning.

## Mouse and keyboard

Roblox's Mac client expects a Mac. Nightcap makes these behave the Linux way:

- **F11** toggles fullscreen.
- **F8** lets you turn the overlays on and off, move, resize and fade them (`overlay.edit_key`).
- **Ctrl + left click** is a left click. On a Mac it would be a right click.
- **Middle and side buttons** reach Roblox as the middle button and the two
  extra buttons, as a Mac mouse would send them.
- **Shift lock and first person** lock the pointer to the middle of the
  window. On Wayland the crosshair is the desktop cursor.
- **Losing focus** releases any held mouse button. Roblox ignores pointer
  movement until the window has focus again.
- **Touchscreens** work as a mouse. The Mac client has no multi-touch input.

## gamescope

System → Launcher → Launch wrapper starts the game through gamescope. At each
start Nightcap reads `gamescope --version`:

| gamescope | What Nightcap does | Shift lock and right-click drag |
| --- | --- | --- |
| 3.17.3 or newer | adds `--expose-wayland --force-grab-cursor --hide-cursor-delay 86400000` if missing | The cursor stays visible and holds still |
| 3.17.1 and older | runs the command as written | The camera turns freely; the cursor is hidden while held |

On 3.17.1 and older, leave out `--expose-wayland`: it leaves gamescope's cursor
stuck in the top-left corner. Arch ships 3.17.1; `gamescope-git` from the AUR
builds 3.17.3 once its libliftoff source points at the fork gamescope now uses:

```sh
paru -G gamescope-git && cd gamescope-git && sed -i 's|emersion/libliftoff|matte-schwartz/libliftoff|' PKGBUILD && makepkg -si
```

## Proxies that read TLS

mitmproxy, Charles and TLS-inspecting work networks sign Roblox's traffic with
their own CA. Put that CA in a PEM file and set it as `network.ca_bundle`
(Settings → Network → **CA bundle (PEM)**). Nightcap gives Roblox the system
CAs plus the certificates in that file, so the game connects through the proxy
and without it. For mitmproxy on its default port:

1. Start mitmproxy once so it writes `~/.mitmproxy/mitmproxy-ca-cert.pem`.
2. Set **CA bundle (PEM)** to the full path of that file.
3. Under **Fixed proxy**, set **Address** to `127.0.0.1:8080`.

With a fixed HTTP proxy on `127.0.0.1` or `localhost` that has no username, the
program listening on that port may also read the game's memory, even if it
didn't start the game. Studio isn't included.

Nightcap's own lookups (Discord place names, server locations) trust the same
set. The launch stops with a message
if the file can't be read or holds no certificates.

## Environment variables

Beyond the config variables above.

| Variable | Effect |
|---|---|
| `NIGHTCAP_METAL=0` | force OpenGL instead of Metal on Vulkan (`--graphics opengl`). Unset, `FFlagDebugGraphicsPreferOpenGL: true` in `fflags.json` does the same |
| `NIGHTCAP_CAMERA=1` | let the client see cameras; off otherwise |
| `NIGHTCAP_HIDDEN_WINDOW=1` | the game draws as usual but never shows a window; the updater's test launches use it |
| `NIGHTCAP_SKIP_UPDATE_CHECK=1` | the game doesn't check Roblox at start |
| `NIGHTCAP_KEEP_MIMALLOC_ENV=1` | keep inherited `MIMALLOC_*` variables, which are cleared by default |
| `NIGHTCAP_PIN_MAIN=0` | stop pinning the client's main thread to performance cores on hybrid CPUs (10 s after start) |
| `NIGHTCAP_PIPELINE_WARM=0` | build each render pipeline at its first draw. By default a background thread builds it as soon as the client creates it, so most first draws don't wait for the build |
| `NIGHTCAP_DISABLE_SESSION_LOG=1` | write no session log |
| `NIGHTCAP_DISABLE_SUPPORT_BUNDLE=1` | write no support bundle |
| `NIGHTCAP_SUPPORT_MAX_LOG_BYTES` | log tail kept in a bundle, 1000 to 1048576 (default 262144) |
| `NIGHTCAP_SUPPORT_OUTPUT_ROOT` | absolute folder for bundles; not the state, data or cache root. Nightcap never changes its permissions |
| `NIGHTCAP_DISABLE_FAILURE_DIALOG=1`, `NIGHTCAP_DISABLE_UPDATE_PROGRESS=1` | no Nightcap dialogs (failure, sign-in, Roblox's own alerts) or no update progress window; an alert then takes its first button |
| `NIGHTCAP_INSTANCE_DIR` | absolute folder for the instance lock and the link socket; default `$XDG_RUNTIME_DIR/nightcap/<install>/`, or `<state>/instance` when that cannot be used |
| `NIGHTCAP_SYSTEM_ROOT` | folder holding `usr/lib/libc++.1.dylib` (also `--system-root`) |
| `NIGHTCAP_PROJECT_ROOT` | absolute folder searched for helper programs under `bin/` |
| `NIGHTCAP_TEXTURE_OVERRIDE_DIR`, `NIGHTCAP_ASSET_OVERLAY_DIR` | move those folders |
| `NIGHTCAP_TEXTURE_DUMP_DIR` | write each texture as `<hash>_<w>x<h>.png`, once per hash and size, to find hashes for overrides; existing files are kept |
| `NIGHTCAP_FILE_TRACE=<text>` | log each file read whose path contains `<text>`, with its redirect |
| `NIGHTCAP_GL_DUMP_SHADERS=<dir>` | save OpenGL shaders (OpenGL path) |
| `NIGHTCAP_PACING=frames` | print each late frame with its UTC time, to match the client's log |
| `NIGHTCAP_PACING_LATE_MS=<ms>` | how long a frame must take to count as late in `[pacing]` reports (default `12.5`) |
| `NIGHTCAP_MEMORY_REPORT=<n>` | periodic memory report |
| `NIGHTCAP_CHARACTER_MOTION=0` | stop giving SGSR 2, FSR 3.1 and TAA the real motion of characters and moving parts, such as a held knife, which keeps them sharp while they move (Metal only); on by default. Every 1,800 frames `[upscale] character motion` and `[upscale] part motion` lines say how many were followed, and with `NIGHTCAP_GPU_REPORT` why the rest were not |
| `NIGHTCAP_GPU_REPORT=<n>` | every `<n>` seconds, `[gpu]` lines with the GPU time per frame from timestamp queries (Metal only), and what the upscaler and character motion cost when they run; compare `graphics.render_scale` settings with it when the CPU caps the frame rate |
| `NIGHTCAP_UPDATE_TRACE`, `NIGHTCAP_WINDOW_TRACE`, `NIGHTCAP_WEBVIEW_TRACE`, `NIGHTCAP_INPUT_TRACE`, `NIGHTCAP_TRACE_ALL` | extra trace lines from the updater, window host, web view helper and input (each key and mouse button event, and the view it reaches); `0` is off |
| `NIGHTCAP_WEBVIEW_TRACE=bodies` | web view traces plus the start of challenge and captcha response bodies, which can hold tokens |
| `NIGHTCAP_UPDATE_COMPATIBILITY_PATH`, `NIGHTCAP_UPDATE_HELPER`, `NIGHTCAP_UPDATE_CANARY_BIN` | point the updater at other files; used by the AppImage |

Programs the installed build starts (`nightcap_launcher`, which also shows
the failure, sign-in and update dialogs and Roblox's own alerts, and
`nightcap_webview_helper`) can
be moved with `NIGHTCAP_LAUNCHER_HELPER`, `NIGHTCAP_FAILURE_DIALOG_HELPER`,
`NIGHTCAP_UPDATE_PROGRESS_HELPER` and `NIGHTCAP_WEBVIEW_HELPER`.

## nightcap

```text
nightcap [options] [<roblox-player:, roblox:, roblox-studio: or roblox-studio-auth: link>]
nightcap [options] <executable> [args...]
nightcap --launcher | --settings
nightcap [--add-to-app-menu] [--open-roblox-links]
```

With no arguments it opens the launcher (Home), unless
`launcher.open_game_directly` or `runtime.headless` is on, there is no desktop
session, or the build has no launcher window. `--play`, any option below or a link
starts the game instead. With no executable it runs the installed client. If that client is missing or too old
to join games, the launcher opens instead, updates it (a first install waits for Download) and then joins (Join game joins at once); without a launcher
window the update runs first in a progress window. The check asks Roblox for 3 s at most, then uses the newest build
it saw last. Starts from the launcher skip it. A link opens in
it, or is handed to the Nightcap already running (a second launch otherwise
exits with "already running"). Only one link per run.

| Option | Effect |
|---|---|
| `--headless` / `--windowed` | run without a window / open one even if `config.yaml` says headless; not both |
| `--graphics metal\|opengl` | same as `NIGHTCAP_METAL` |
| `--vr` / `--no-vr` | `vr.mode` `on` / `off` for this launch; not both |
| `--launch-uri <link>` | same as the positional link |
| `--profile <file>` | write a frame-timing trace for ui.perfetto.dev (Metal path); `tools/graphics/summarize_profile_trace.py TRACE...` prints a Markdown table, one column per trace |
| `--continue` | calls to unbound imports log and return 0 instead of aborting; always on for the installed client |
| `--system-root <dir>` | the Darwin system root the client loads from |
| `--child` | run a program the client spawned, under the session that started it; needs a running Nightcap |
| `--play` | start the game without opening the launcher |
| `--launcher` / `--settings` | open the launcher on Home / on its Settings pages; must be the only argument |
| `--add-to-app-menu` | AppImage: turn on `runtime.app_menu_entry` and add the entry now; a package's own entry already does this. Then exits |
| `--open-roblox-links` | make Nightcap the default app for `roblox-player:` and `roblox:` links in `~/.config/mimeapps.list`, the same as Settings > Launcher > Open Roblox links with Nightcap. From an AppImage it adds the app menu entry first, since links need one. Fails in the Flatpak, which can't change the desktop's defaults, and when a `<desktop>-mimeapps.list` still picks another app. Then exits |
| `--version`, `--help` / `-h` | print and exit |

Exit codes: 2 for a command-line error, 1 for a failed launch. The link is
erased from the process's arguments after parsing.

## nightcap-updater

| Command | Effect |
|---|---|
| `update [--startup-preflight] [--no-latest-check] [--skip-canary] [--automatic]` | install or update the client; prints the active payload ID. `--startup-preflight` never asks Roblox for the latest build; `--automatic` (the launcher's own installs) does nothing while `updates.automatic` is off |
| `update --product studio [--automatic]` | the same for Roblox Studio |
| `assess [--product studio] [--offline]` | print `<state> <installed> <newest> [stale] [size=<bytes>]` without downloading. The state is `missing`, `current`, `available` (newer build out, this one still joins) or `required` (more than `required_after` minor versions behind, an older major version, or a release Roblox took back). `stale`: Roblox didn't answer, so `<newest>` is the build it served last. `size`: the download size of `<newest>`, given only while Roblox is missing and Roblox answered. `--offline` uses that build instead of asking Roblox. Studio is never `required` |
| `check-latest [--product studio]` | print the published version name and client version |
| `verify-current` | fully verify the installed client; prints its payload ID |
| `status` | print `update.json` and `current.json` as JSON |
| `prepare-client OUTPUT ZIP CLIENT_VERSION` | unpack a local zip of a catalog build into an empty `OUTPUT` |

How it decides: a build listed in `roblox_compatibility.json` (matched on
version name, client version and the executable's `LC_UUID`) becomes current as
soon as it verifies. Any other build runs two test launches of `nightcap`
(isolated home, XDG roots and instance lock; exit 5 s after the first frame).
Their window stays hidden. If a hidden launch fails, it runs again with the
window showing, for about 8 s. A build that fails them is installed
anyway, with a warning and the test launch's log in the updater's message, since
an older build can't join games either. `required_after`
in `roblox_compatibility.json` (0 to 100, default 1) sets how many minor versions
an installed build may fall behind before it counts as too old to join games. When Roblox takes
a release back, the updater installs the build it serves instead. Old builds
are deleted except the current one and a newer one already downloaded;
`NIGHTCAP_KEEP_OLD_PAYLOADS=1` keeps them all. Downloads
come from `setup.rbxcdn.com`, capped at 1 GiB. The updater takes a lock and
waits up to 10 minutes for another update (30 s for the store).

## Other programs

| Program | Usage |
|---|---|
| `nightcap-loader-probe` | `[--list] [--system-root DIR] <executable>`: load without running, list unbound imports by library |
| `nightcap-macho-inspect` | `[--summary\|--dylibs\|--rebases\|--binds\|--exports] <file>` |
| `nightcap-darwin-tbd` | prints the TBD stub of the libSystem table |

## Build options

Passed to CMake with `-D`. `AUTO` uses the library when found, `ON` requires
it, `OFF` skips it.

| Option | Default | Effect |
|---|---|---|
| `NIGHTCAP_SDL` | `AUTO` | SDL3 window system for AppKit; without it only the headless backend exists |
| `NIGHTCAP_CURL` | `AUTO` | libcurl for URL loading; without it every request fails |
| `NIGHTCAP_UI` | `AUTO` | the Kirigami launcher (`nightcap_launcher`) and its dialogs (Qt 6.8+); without the launcher window, a plain `nightcap` starts the game; under `AUTO`, a build without SDL3, FreeType/Fontconfig or the updater still gets the dialogs |
| `NIGHTCAP_WEBVIEW` | `AUTO` | the WebKitGTK helper behind the client's in-app browser |
| `NIGHTCAP_LIBSECRET` | `AUTO` | desktop keyring support |
| `NIGHTCAP_KWINDOWSYSTEM` | `AUTO` | Glass (`launcher.blur_desktop`) on KDE Plasma older than 6.7, through KWin's own blur |
| `NIGHTCAP_FFMPEG` | `AUTO` | libavcodec for AAC, H.264 and HEVC |
| `NIGHTCAP_VR` | `AUTO` | OpenXR VR; needs the OpenXR headers at build time, and loads the loader only when VR is on. A build without it has no VR tab, and `--vr` logs that and starts on the desktop |
| `NIGHTCAP_BUILD_LIBCXX` | `ON` | build the Mach-O libc++ |
| `NIGHTCAP_LLVM_SOURCE_DIR` | `~/.cache/nightcap-llvm/src` | llvm-project 23.1.4 sources |
| `NIGHTCAP_LIBCXX_CACHE_DIR` | `~/.cache/nightcap-llvm/libcxx` | built copies of the Mach-O libc++ (the 4 most recently used), reused when the tools, toolchain, options and Darwin sysroot all match; empty keeps none |
| `NIGHTCAP_DISCORD_APPLICATION_ID` | bundled | Discord application behind `integrations.discord_rpc.app: nightcap` |
| `NIGHTCAP_WARNINGS_AS_ERRORS` | `OFF` | treat warnings as errors |
