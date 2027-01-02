# Changelog

This file lists Nightcap Mac's releases.

## 0.3.5 - unreleased

### Launcher

- **Launcher won't open:** on desktops that set `QT_QUICK_CONTROLS_STYLE`, it could fail with `No module named
  "Nightcap"`. It now always uses its own style.
- **Tray icon:** it's there whenever the launcher is running, with its window open or hidden. It used to show only
  after Minimize to tray.
- **Minimize to tray:** closing the launcher during a game keeps it in the tray. It used to quit.
- **Tray menu:** Open Launcher, Show Server Location, Copy Server Link, Rejoin Last Server, Close Game and Close
  Launcher.

### Overlay

- **Controller overlay triggers:** they fill as far as you pull them, and ease back when you let go. They used to light
  all at once.
- **Frame rate and ping when your connection drops:** they stay on screen until you leave the game. The ping reads `--`
  while it can't be measured, and comes back with the connection.

### Game

- **Shift lock cursor:** pick your own under Mods › Cursors.
- **Joining from the website after an update:** if Nightcap was open while it updated, it closed and never joined.
- **System cursor:** shows your desktop's hand over things you can click. It used to stay an arrow.
- **Roblox's frame rate limit:** you get the rate you pick on PCs that take longer to put a frame on screen. A limit of
  144 could run at 135, and 240 at 210.

### Sign-in

- **Locked keyring:** the Player keeps your saved sign-in when your keyring is locked as it starts, and you're signed in
  again next time it's unlocked. It used to be deleted. Roblox Studio keeps its saved Roblox cookie the same way.
- **Signing out:** Nightcap comes back at the sign-in screen. It could close with `Nightcap is already running`.

### Roblox Studio

- **Importing models:** clicking or typing in the Import Preview window could crash Studio.
- **More windows:** New and Open from Roblox could show Studio's splash for a moment and then open nothing, until every
  Studio was closed. If the process that connects Studio's windows is closed or crashes, it starts again at once and the
  open windows carry on.
- **Studio not responding:** opening Studio while the open one is frozen now says so. It used to do nothing.

## 0.3.4 - 2026-12-31

### Overlay

- **Move overlays:** press F8 in game to drag the frame rate, ping and server location anywhere on the screen. They stay
  where you put them, and Reset puts them back. They line up with each other, or with a grid while you hold Shift.
- **Overlays page:** everything that shows over the game has its own page in the launcher, out of Game. The F8 key is
  set there by pressing the one you want: any key, a modifier by itself, or the middle or a side mouse button.
- **Turn overlays on in game:** F8 also shows the ones that are off, as empty outlines. Click one to turn it on, and use
  the switch on its card to turn it off. Ping and FPS share a card, with a switch each, and the server location's card
  has one for the country flag.
- **Overlay size and opacity:** in the same mode, point at an overlay to resize it or change how see-through its
  background is. Scrolling or pulling a corner resizes it too, and holding Shift while you pull resizes it from the
  center.
- **Keys and mouse overlay:** shows the keys you press, your clicks and which way you move the mouse, for clips. Pick
  Keycaps, Outline or Pill, which keys it has and what it shows of the mouse, on its card or in Settings > Overlays.
  Nothing lights up while you type in chat.
- **Controller overlay:** the same overlay turns into an Xbox or PlayStation controller when you use one, with every
  button, trigger and stick, and back when you use the keyboard or mouse. Device on its card, or in Settings > Overlays,
  keeps it on one of them. Controller picture in Settings > Overlays picks Xbox or PlayStation yourself.

### Game

- **Anti-AFK:** a switch under Settings → Game → Input, so Roblox doesn't kick you after 20 idle minutes. It's off by
  default.
- **Controllers plugged in while the game is open:** they now work when the game runs in a network namespace of its own.
- **Cursor disappearing in gamescope 3.17.3 and newer:** it stays visible when you go into first person with right click
  held, and after 10 seconds of holding the camera.
- **Local proxy tools:** one set as the fixed proxy on `127.0.0.1` can read the game no matter how you opened it. In every
  package but the Flatpak, it had to start the game itself.

### Launcher

- **Text size:** changing it no longer resizes the launcher's window, or leaves its contents in one corner of a tiled
  window.

### Roblox Studio

- **FFlags for Studio:** Studio reads its own `fflags.json`, in `~/.config/nightcap/studio/`. The game's flags stay
  separate.
- **Black edges around Studio's menus on X11:** menus show only their own rounded shape, with or without a compositor.
- **Studio's Manage audience window:** it no longer opens empty.
- **Closing the first of several Studio windows:** the ones left open can open places again, also when that window
  crashed. The next one crashed as it started.
- **Copying between two Studio windows:** an instance now brings its children with it.
- **Ctrl+Shift+V in Studio:** it pastes text while you type, in the command bar for example, instead of showing a JSON
  error. Copied objects still go into what you have selected.
- **Studio freezing on X11:** letting go of a camera drag with the pointer over an open menu no longer locks it up.

## 0.3.3 - 2026-12-29

### Launcher

- **Edit on roblox.com:** the button now opens the place in Studio.
- **Links and files:** Settings > Launcher has a switch each for Roblox links, Roblox Studio links and place files, on
  both the Player's and Studio's side.
- **Game shortcuts:** the ⋯ button next to a game on the Servers page puts it on your desktop or in the app menu, with
  its icon. The shortcut opens straight into the game. Not in the Flatpak.
- **Servers page:** copying a server's link and removing it from the list moved into the ⋯ menu.
- **Opening the launcher on Studio's side:** it no longer updates and test-launches the Player. That waits until you
  switch to the Player's side.

### Settings

- **Settings are sorted by what they change:** Roblox (Game, Graphics, Mods, FFlags), Online (Network, Discord) and
  Nightcap (Appearance, Launcher, System).
  - Game now has audio devices, launch options, Do not disturb and No window.
  - Mods now has character sounds, and Appearance has the app icon.
  - The new Launcher page has starting, the server list, links, files and the app menu.
  - System keeps updates, sign-in, storage and logs.
  - Studio's side has the same headings and order, and no longer shows After Play settings, which only the Player uses.

### Game

- **Joining games after Roblox takes an update back:** Nightcap now goes back to the version Roblox serves. Before, it
  stayed on the newer one, and every game closed with "Error while sending data, please reconnect".
- **Test launches after a Roblox update:** they run without a window. One only opens if the hidden run fails.

## 0.3.2 - 2026-12-28

### Roblox Studio

- **Mac title bar for Studio:** a switch in Studio's settings hides your desktop's window frame and puts close, minimize
  and zoom buttons in the File, Edit and View row, on the left or the right. Off by default.
- **Studio plugins:** they load now if your home folder is a symlink, like on Fedora Atomic or Bazzite.
- **Studio after it restarts itself:** File, Edit, View and the other menus no longer go missing.
  - Studio no longer closes by itself soon after.
  - Message boxes, the color picker and links to the browser work.
  - Opening Studio again brings its window to the front.
- **Login via Browser:** with two Studios open, the sign-in goes to the one that asked for it.
- **Studio's camera:** right-dragging while moving works on desktops that only send the pointer's position, like niri
  running in a window.
- **File, Edit and the other Studio menus:** after you close one by clicking its name, one more click opens it again.
- **Text in Studio:** letters in a word line up now. Some, like "u" and "d", sat a pixel too low.

## 0.3.1 - 2026-12-28

### Roblox Studio

- **Studio's menu bar:** File, Edit, View and the other menus no longer go missing for some people.
- **Sign-in window on some systems:** it no longer fails to load when the desktop session or the system's `bwrap`
  carries extra privileges. Studio showed "Embedded Web Browser fail to load".
- **Quick Sign-in in Studio:** signing in from another device now works instead of ending in "Embedded Web Browser fail
  to load".
- **Login via Browser in Studio:** your browser can now hand the sign-in back to Studio. If it opens another app, turn on
  Browser sign-in under Settings > System on the launcher's Studio side.
- **Studio crashing on start:** it now opens when your system sets `QT_QPA_PLATFORM`, which many Wayland setups do.
- **File windows in Studio:** opening and saving files uses your desktop's file window on every desktop, not only KDE.
  Desktops without one get Nightcap's.
- **Studio's size:** `QT_SCALE_FACTOR` and `QT_SCREEN_SCALE_FACTORS` no longer make Studio bigger than your other apps.
- **Signing out of Studio:** it no longer gets stuck on "Closing down all open places..." or crashes afterwards.
- **Studio in the Flatpak:** it now opens with a long user name. With about 16 letters or more, nothing happened.
- **Studio not opening:** when it can't start, or isn't installed yet, you now get a message instead of nothing.
- **Opening Studio twice:** the app icon now brings the open Studio to the front.

### Game

- **The Player's preferences:** 0.3.0 began saving them in `~/Library/Preferences`. It no longer does.

## 0.3.0 - 2026-12-28

### Roblox Studio

- **Roblox Studio on Linux, built into Nightcap:** Studio's Mac version runs on Nightcap's own macOS layer, the same one
  that runs the Player, with its windows, menus and 3D view built for Linux desktops. Install, update and open it from
  the launcher.
- **Your experiences in the launcher:** open yours or your groups' from the Experiences page, or pick up a recent one
  from Home.
- **MCP:** the MCP page connects Studio to AI apps on your computer.
- **Wayland and X11:** Studio runs on both.

### Launcher

- **A more finished look:** consistent lines and controls across Settings, switches
  grouped under dropdowns, a play bar that matches the sidebar, clearer headings and hover feedback, and pages that
  fade in.
- **Three new background scenes:** Starlight, Nightcap's mark in twinkling characters; Night city; and Lanterns.

### Settings

- **Grass distance:** the grass Fast Flag now takes a number instead of only turning grass off. 0 still turns it off.
- **Integer Fast Flags** stop at 2147483647, the largest number Roblox's integer flags can hold.

### Game

- **Sharper High-DPI on Wayland:** with High-DPI rendering turned on in Settings, the 3D world stays sharp at
  fractional and integer desktop scales. Menus and text follow the desktop scale.
- **Sharp moving characters in a crowd:** with many characters on screen, SGSR 2, FSR 3.1 and TAA followed only the few
  nearest the camera, so zooming out could blur even your own. Yours now comes first, then the largest near you or the
  camera, up to 200 pieces or as many as your PC has time for.
- **Navy and magenta blotches in some games:** games that posterize with a huge fog color, such as Nullscape, turned
  grays navy and magenta and crushed soft lighting under Metal. Colors without fog now stay as the game made them.
- **Lower input delay under a frame rate cap:** after a slow frame, every later frame waited longer before it was shown.
  The wait now goes away again.
- **Roblox's downloads are kept on disk:** they went to `/tmp`, which often takes up memory and is emptied on a reboot.
  They're now in `~/.cache/nightcap/player`, and Clear Roblox cache clears them too.
- **Less work for your graphics card:** the shaders that color each pixel now run about 50% faster, measured on an
  RTX 4090. You'll notice it most when your graphics card is what holds your frame rate back.
- **No more crash report when you quit:** Roblox's own crash reporter crashed each time you closed the game, which some
  desktops show as a crashed program. It now closes normally.
- **Local proxy tools:** with a proxy on your own computer set in Settings, the game now starts with `HTTPS_PROXY`
  already set, so tools that check how it was started see it.
- **Opening chat with / on other keyboard layouts:** on layouts such as German, only the key where a US keyboard has /
  opened chat. The keys that type / now open it too, including the one on the number pad.

## 0.2.7 - 2026-12-24

### Game

- **Signing in on every start with the AppImage:** when your system language wasn't English, the sign-in was never
  saved. It now is.
- **Teleports with Close when leaving a game:** with the setting on, a teleport to another server or place closed
  Roblox. Now only leaving the game does.
- **VRR frame rate limit:** a new VRR choice caps the game just under your screen's refresh rate, for adaptive sync. It
  uses FIFO presenting, and is greyed out when your screen or desktop setting rules it out.
- **Display frame rate limit:** choosing Display changed nothing. It now caps the game at your primary screen's refresh
  rate.
- **Off-center cursor in first person:** on Wayland, moving the mouse while closing the Esc menu could lock the cursor
  beside the center, further off at low frame rates. It now locks in the center.
- **Shift Lock turning the camera:** on Wayland, turning on Shift Lock while moving the mouse could snap the camera in
  a random direction. It now keeps facing the same way.
- **Blurry, trailing characters with TAA:** with the camera still, a moving character was blended with its old poses.
  Those are now dropped, and hands and arms no longer leave faint outlines on the ground.
- **Sharp moving characters:** SGSR 2, FSR 3.1 and TAA now follow the real movement of the characters around
  you, near or far, and of moving parts such as a knife on your back, so they no longer blur or ghost while they move.
  `NIGHTCAP_CHARACTER_MOTION=0` turns it off.
- **Flickering edges with SGSR 2 and FSR 3.1:** hard edges and fine detail lost their history when nothing had changed.
  They now stay steady and sharper while standing still.
- **Cleaner sharpening:** the bright and dark halos along hard edges are much fainter, most noticeably at high sharpness.
- **Country flag in the server location popup:** a new Country flag setting shows the flag instead of the country code.

### Launcher

- **Copy server links:** each server on the Servers page has a button that copies a link friends can join with, and the
  tray menu has Copy last server link. The join box opens these links too.
- **Discord's join button:** it opened the game on any server. It now opens the one you're on.
- **Rejoining a server that shut down:** Rejoin now joins another one of the game.
- **No more open and closed labels:** player counts and Remove closed servers are gone too.
- **Open log folder crashing the file manager:** on desktops whose portal starts without a display, folders and links
  opened from the launcher crashed the program they opened in. The launcher now opens them itself there.

## 0.2.6 - 2026-12-20

### Game

- **Close when leaving a game:** a new Game > Window setting closes Roblox when you leave a game. Teleports don't count.
- **Shift lock and camera drag under gamescope:** both now hold the pointer, so the camera turns all the way round.
  On gamescope 3.17.3 or newer, Nightcap adds `--expose-wayland --force-grab-cursor`, which also keeps the cursor visible.
- **Build tab opens again:** opening the Build tab on Roblox 0.751 no longer crashes the game.

### Accounts

- **Signing in after an expired sign-in:** when a saved sign-in had expired, signing in again went straight back to
  the sign-in screen, on every launch. The new sign-in now replaces the old one, and sign-ins already stuck this way
  work again on the next launch.

### Install

- **Flatpak starts again:** the Flatpak failed at launch because libyaml was missing. It now ships its own copy.

## 0.2.5 - 2026-12-18

### Graphics

- **Frame rate caps hold their number:** frame rate caps ran a little below their set number, with uneven camera
  motion. The game now gets the frame rate it asks for.

### Launcher

- **Launch wrapper and environment variables:** System → Launcher can start the game through gamescope,
  gamemoderun, prime-run or obs-gamecapture, and pass your own environment variables. Under gamescope the game
  opens fullscreen, so stretched resolutions work.

## 0.2.4 - 2026-12-18

### Roblox

- **Pre-roll ads no longer crash the game:** Roblox 0.751 crashed a few seconds into a game when Roblox showed an
  ad before it. The ad now plays with sound in a borderless window over the game on Wayland desktops that allow it,
  or in its own window elsewhere, then closes and hands control back to the game. The ad page gets no sign-in and
  keeps no cookies.
- **No crash around ads:** the game no longer crashes shortly after Roblox shows an ad.

### Graphics

- **GPUs without Vulkan 1.3 draw with OpenGL:** on Automatic, Nightcap now uses OpenGL when no GPU can run Metal on
  Vulkan, instead of rendering the game on the CPU.
- **No crash on CPU rendering:** the game no longer crashes at startup when the system's software Vulkan driver
  (llvmpipe) uses a different LLVM version than Nightcap, as happened with the AppImage.
- **Signing in and switching accounts no longer crash:** the game crashed inside the graphics driver when Roblox
  restarted its app after a sign-in or account switch, and the new sign-in could be lost with it.

### Launcher

- **Mods are back:** a new Mods page picks your own font and cursors and holds your custom files and texture
  packs; character sounds are on Sounds again. Nightcap serves your files when Roblox reads its own, so nothing
  in the client is patched or overwritten. Everything lives in `~/.local/share/nightcap/mods/`. Sky packs stay
  gone.
- **Texture packs work under OpenGL:** PNGs in the textures folder now replace the game's textures when it draws
  with OpenGL, as they do with Metal.
- **Texture packs update while you play:** added and edited PNGs show without a restart, and the log says why a
  file shows nowhere. Font, Cursors and Sounds open their folder, and Sounds can reset every sound at once.

### Overlay

- **The overlay shows under OpenGL:** FPS, ping and server location now draw when the game renders with OpenGL.
- **Server location shows after you leave a game:** the overlay named the region only for the games before your
  first leave; every game you joined after that showed none.
- **Server locations from measured lists:** servers are named from Nightcap's own list of measured Roblox server
  blocks, downloaded daily, then a community list downloaded weekly, and ipinfo.io is asked only about servers on
  neither. A server nobody has placed no longer shows as San Mateo. Session logs record each server, its
  datacenter and where its location came from. A server with no STUN server in its block now gets a ping, timed
  through one in the same city.

## 0.2.3 - 2026-12-15

### Roblox

- **Roblox 0.750 and later start again:** the client no longer crashes on startup right after
  `NamedMutex(name:InstallerInfo.log)` in the log.

### Install

- **The AppImage opens on systems that set a QML path:** with `QML_IMPORT_PATH` or `QML2_IMPORT_PATH` set, the
  launcher loaded the system's Kirigami, printed `qmlRegisterType requires absolute URLs` and never opened.

### Launcher

- **Appearance page:** the launcher's look moved out of System into its own page under Personalize: title bar,
  corners, opacity and text size. Roblox's light or dark menus moved to Game as **Roblox menus**,
  and the Visuals page is gone.
- **Launcher themes:** Appearance opens with a Theme card, each theme shown as a small picture of the launcher in
  its colors, and a separate switch for your desktop's colors that works with any theme. Picking a theme sets the
  settings below it in one step, which one undo takes back.
- **Accent color:** the Theme card has accent swatches under the themes, plus any color you pick. The accent colors
  Play, the current page and switches, and keeps text on it readable.
- **Background pictures:** Appearance can put a picture, still or an animated GIF or WebP, under the whole launcher.
  Its own background and cards stay on top and let the picture show through; Dim sets how much, with fit and blur
  beside it. Animations move while the launcher is on screen and stop while the game runs.
- **Scenes:** the background can also be one of seven built-in animated scenes: Moonrise, Abyss, Hanami,
  Suminagashi, Rain on glass, Fireflies and Aurora. They draw on the graphics card, so Appearance has a Rendering choice:
  Automatic uses the GPU only while a scene is chosen. Picking a scene while the launcher draws on the CPU reopens it
  on the GPU, back on Appearance.
- **Glass:** with Window opacity below 100%, Surface's Glass switch has the desktop blur what shows through the
  launcher, like frosted glass. It works on KDE Plasma, GNOME 51 or later, Hyprland, niri, COSMIC and other desktops
  that support blurring behind windows; where the desktop can't, the switch isn't shown.
- **Your own themes:** the **Save current look** tile beside the themes keeps the accent, background,
  opacity, glass and corners together under a name, with a picture of the launcher as its tile. Saved themes sit
  beside the built-in ones for one-click switching, can be updated, renamed or deleted, and live in
  `~/.local/share/nightcap/themes/` as one folder each.
- **Two columns on wide windows:** settings pages lay their cards out in two columns when the window has room, each
  card its own height, and go back to one column on narrow windows. A card alone in its section spans both
  columns and splits its own rows in two, at a subheading where it has one.

### Input

- **The cursor holds still in shift lock and right-click drags (X11):** a cursor left visible while the camera
  turns, such as the System cursor arrow or Roblox's shift lock ring, no longer drifts and snaps back to its spot.
- **Steam overlay on Wayland:** started from Steam, Shift+Tab opens Steam's overlay without forcing X11. While the
  overlay is open it takes the keyboard and mouse, and the game gets them back when it closes.

### Audio

- **Mic delay on PulseAudio no longer builds up:** an SDL bug can leave mic audio queued and growing; Nightcap
  now notices it and drops the backlog, which used to take a mute and unmute.
- **Robotic mic on PipeWire and ALSA:** the mic hands its audio over every 10 ms instead of every 5 ms, so a busy
  moment no longer cuts pieces out of your voice.

## 0.2.2 - 2026-12-12

Roblox posted [a reminder about third-party apps, launchers and
extensions](https://devforum.roblox.com/t/a-reminder-about-third-party-apps-launchers-and-extensions/5027773):
tools that modify the Roblox app, its files or its memory break its Terms of Use. This release follows it. Nightcap
no longer patches the client, replaces its assets or sets FFlags outside Roblox's allowlist.

### Input

- **Controllers work in game:** Xbox and other controllers' sticks and triggers now move and steer in Roblox,
  and the Home button reaches the game.
- **D-Pad works in game:** the D-Pad now reaches Roblox on every controller. The client builds a controller's
  D-Pad from four `Direction Pad` buttons that Nightcap did not publish.
- **A, S and D work with Plasma Keyboard:** the desktop's typing features now apply only while you type in a text
  box, so holding a movement key walks instead of opening KDE's accent picker.

### Graphics

- **Frame generation is gone:** it added input delay and its extra frames often never reached the screen. A saved
  `frame_generation` setting is ignored and removed from the config.
- **Render scale works without patching Roblox:** below 100, Nightcap draws the scene smaller itself and upscales
  it. Shaders still see the game's full screen size, so ambient occlusion, clouds and other screen effects stay
  lined up with the scene.

### Roblox

- **Nightcap no longer patches Roblox:** the back button is gone. Roblox's own title bar now shows inside the
  window.
- **Custom assets are gone:** Roblox's Terms of Use don't allow replacing the client's assets, so the sky, font,
  cursor and character sound pickers, texture packs and the asset folder are removed. Roblox always uses its own
  files. Saved asset settings are ignored and removed from the config, and files you added stay where they were.
- **Real ping:** the overlay times the round trip to Roblox's server in the game server's datacentre once a
  second. Where it finds none, no ping is shown rather than a guess from the game's traffic.
- **VR is gone:** Play in VR and the VR page are removed, and the game always starts on the desktop.
- **Fleasion support is gone,** along with its settings. Saved Fleasion settings are ignored.
- **Nightcap's flags go through Roblox's own allowlist:** Nightcap no longer uses FFlags outside
  the allowlist. Its update-status, thumbnail and VR flags stop applying; `fflags.json` works as before.
- **Always the latest Roblox:** the updater installs Roblox's newest build and keeps only that one. A build that
  fails its test launch is installed anyway, with a warning, because an older build can't join games. Rollback,
  held-back builds and `nightcap-updater rollback` are gone, along with the "can't run yet" notice in the
  launcher.
- **Roblox's own crash handler runs:** the game and Studio now start Roblox's crash handler and connect to it
  as they do on a Mac, instead of Nightcap switching crash reporting off in the game. A crash writes a report of a
  few MB with every thread's registers, stack and loaded modules. The handler has no network, so its reports stay
  in `~/Library/Logs/Roblox/crashes/`.
- **Teleports keep the overlay:** moving to another server in the same game no longer counts as leaving it, so
  the overlay, ping and Discord status carry on. Being disconnected later still counts.
- **A damaged install record no longer blocks updates:** if Roblox's `current.json` is unreadable, the next build
  replaces it instead of failing to install.
- **Signing in is remembered:** when a reply from Roblox set several cookies at once, only the first was kept,
  so a sign-in could be lost when the game closed. Every cookie in a reply is now kept and saved.

## 0.2.1 - 2026-12-09

### Graphics

- **No more stutter when moving:** Graphics memory the game lets go of is now freed on a background thread
  instead of mid-frame, which stalled frames for 20-40 ms.
- **Skip tiny shadows is gone:** small objects cast shadows the way Roblox draws them.
- **`NIGHTCAP_FFLAGS_TRACE` is gone:** the session log no longer lists which FFlags the client accepted.

### Accounts

- **Switching accounts restarts Nightcap:** Switching accounts or signing out in Roblox now restarts Nightcap
  as the new account instead of rebuilding the game in place, which could crash it on AMD graphics. Your other
  accounts stay in the switcher. Signing in when Nightcap started signed out doesn't restart it.

## 0.2.0 - 2026-12-09

### Graphics

- **Frame generation (Settings > Graphics > Frame rate):** Nightcap shows a frame made between each two the
  game draws, so the frames on screen roughly double. It works with or without an upscaler. Menus and other UI
  stay sharp because they come from the real frame. When it would show fewer frames than it adds, it first
  works out motion at half size; if that still isn't enough, or the game falls under 60 real frames a second,
  it pauses. It stays off in VR.
- **Game data the GPU reads every frame stays in video memory:** On graphics cards with their own memory, the
  game's per-frame data moves into video memory the first time it's drawn with, and only the parts the game
  changes are sent over before each submission. The card no longer reads it from system memory on every draw. It
  uses up to an eighth of video memory (at most 512 MB); past that, data stays where it was.

### Mouse

- **The cursor stays visible in first person with System cursor on:** The desktop cursor sits at the centre of the
  view, as the game's own cursor does, and is still there when you zoom back out.
- **Alt-tab leaves the pointer where it was:** Switching away while the game holds the mouse leaves the pointer at the
  centre in first person, or where a drag began, instead of at an edge or corner of the window.
- **System cursor switches while you play:** Turning it on or off changes the cursor in the running game, without a
  restart.
- **Shift lock after a right-click drag:** Turning shift lock on during a right-click drag, or just after one, no
  longer sometimes leaves the cursor where the drag was instead of at the centre (Wayland).

### Roblox

- **Roblox 0.750 installs:** Nightcap finds the FRM profile code in 0.750, so the new build passes its test launch
  instead of being turned down, and small shadows stay culled on it.
- **New Roblox builds can pass without a Nightcap release:** The test launch checks Nightcap's patterns before
  patching the client. It checked after, so two patches that had just applied counted as missing and every
  build not yet on Nightcap's list failed.

### Launcher

- **A Roblox update that can't run yet says so:** When a new Roblox fails Nightcap's test launch, the launcher
  tells you once that you're staying on the build you have, which still joins games, and that it tries again
  after Nightcap updates. Home then stops offering that build instead of showing an Update that does nothing.

## 0.1.2 - 2026-12-08

### Performance

- **Less stutter in new games:** Render pipelines are built on a background thread as soon as the game creates
  them, instead of at their first draw. Games you haven't played before, and games after a Roblox update, hitch
  less while new effects and areas load. `NIGHTCAP_PIPELINE_WARM=0` turns it off.
- **CPU cores setting:** Graphics → Tuning has a slider for how many CPU threads the game may use, fastest
  cores first. Roblox is told the same number, so it doesn't crowd extra workers onto the cores it has.
- **Lighter frame recording:** Metal calls are recorded for the encode thread with less work per call and no
  per-frame table allocation. On CPUs with few cores, where the game and the encode thread share a core, a
  busy frame's encode finishes about 2.5% sooner.

### Game and graphics

- **Renderer setting:** Graphics → Tuning picks the renderer: Automatic, Metal (Vulkan) or OpenGL, in place of
  setting `NIGHTCAP_METAL` by hand.
- **Fast typing in chat:** Letters typed quickly in chat all arrive, instead of some being dropped.

### Install

- **Flatpak keeps game settings:** Graphics quality, the frame rate cap, the theme and Roblox's caches stay
  between launches in the Flatpak, instead of resetting every time the game starts.
- **Flatpak file gets updates:** Installing `Nightcap-Mac-x86_64.flatpak` from a release now sets up updates. An
  install from an older copy of the file never sees updates; install this one once, or use the `.flatpakref`.

### Launcher

- **Update banner:** Home shows a strip across the top while Roblox or Nightcap is out of date, with a button to
  update. Nothing on the page moves to make room.
- **New releases show right away:** Nightcap is checked every time the launcher opens, instead of at most once
  every six hours, and again, with Roblox, when a game started from the launcher closes. A Roblox that came out
  while you played waits for Download, unless yours can no longer join games.
- **Join button:** The Servers page's join field has a Join button, so pressing Enter is no longer the only
  way to join.
- **Private server share links:** Links from a private server's Copy link button
  (`roblox.com/share?code=…&type=Server`) join that server. Nightcap asks Roblox which server the link is for,
  using your Roblox sign-in, only when you press Join on one.

## 0.1.1 - 2026-12-07

### Game and graphics

- **Intel graphics:** Textures no longer show up as speckled noise on Intel GPUs whose memory the CPU caches
  separately, such as Gemini Lake, Apollo Lake and Meteor Lake. Texture uploads and shared buffers now reach
  the GPU in full.
- **Cursor in fullscreen:** The game sees the mouse where it is after you switch to fullscreen on Wayland.
  Before, hovers and clicks landed above the cursor by the distance the window had been from the top.
- **Wayland sessions stay up:** The game window shows as soon as it's made, not with Roblox's first frame,
  so wlroots compositors such as Umbriel no longer crash the desktop when the game starts. A window restored
  to fullscreen no longer freezes.
- **Steadier rendering:** Frames drawn out of order no longer leave textures in the wrong state on the GPU,
  and the window no longer reuses a frame's wait before the GPU has finished with it.
- **Overlay update rate:** Choose how often the frame rate and ping change, from every 0.25 s to every 4 s,
  in Settings (`overlay.update_interval_ms`, 0.5 s by default).

### Launcher

- **Typing "/":** "/" reaches chat and other text boxes while one is focused, and the keypad's divide key
  types it too.
- **Your file picker:** Every Browse button opens your desktop's file picker, on KDE and elsewhere, then
  falls back to kdialog, zenity or the launcher's own picker.
- **AppImage on openSUSE:** The launcher starts on openSUSE; the AppImage had been missing libraries some of
  its settings controls need.
- **Clearer shadow setting:** Skip tiny shadows says that small or far-off parts lose their shadows.

### Install

- **Nix without compiling:** The flake's `nightcap-mac` package installs the release AppImage, so Nix and
  NixOS need no build and no binary cache setup. The source build is `nightcap-mac-src`.
- **One checksum file:** Releases carry one signed `SHA256SUMS` instead of a `.sha256` file per download.

## 0.1.0 - 2026-12-06

### Game and graphics

- **Roblox's Mac client on Linux:** Nightcap runs Roblox's macOS desktop client through its own Darwin layer
  and draws its Metal graphics with Vulkan.
- **Your own Vulkan driver in the AppImage:** The AppImage uses your system's Vulkan driver even when its
  libraries sit outside the usual folders, as RADV's LLVM does on Gentoo, instead of falling back to OpenGL.
- **Pick your GPU:** Choose the GPU to render on in Settings > Graphics (`graphics.gpu`). Two cards of the
  same model are told apart, and listing them keeps no graphics driver loaded in the launcher.
- **VR:** Play in any OpenXR headset.
- **Overlays:** Show your frame rate, ping and the server's location while you play.
- **Stick deadzone:** Controllers that drift stop moving your character. Set it with the Stick deadzone slider
  in Settings > Game > Input (`input.controller_deadzone`); it's off by default.
- **Smooth voice chat:** Your mic reaches voice chat every 10 ms, evenly, instead of in choppy bursts.
- **No stalls from the terminal:** A terminal that stops reading never stalls the game, and the session log
  keeps all of its output.
- **UI sized for your screen:** Games see each monitor's size at 96 dpi, so their UI is laid out for the
  screen you play on.
- **Thumbnails that load:** Thumbnails are fetched one batch at a time, at most 4 a second
  (`DFIntBatchThumbnailMaxReqests` 1, `DFIntBatchThumbnailJobRunsPerSecond` 4), so paging quickly through
  images doesn't trip Roblox's rate limit and leave them blank. A value in your FFlags still wins.

### Launcher

- **A launcher of its own:** Open it from the app menu. Home has Download Roblox with its size on first start
  and the last three servers you can rejoin. Servers lists up to 100 past servers, each with its game icon and
  whether it still runs. Rejoin repeats the original join, private servers included, and a box joins any game
  by ID or roblox.com link.
- **Play from any page:** Play, Play in VR and Skip launcher sit at the bottom of every page, and `--play`
  skips the launcher. `launcher.after_play` keeps the launcher, hides it to the system tray or closes it once
  the game shows. The tray menu opens the launcher, rejoins the last server or stops the game, and Reopen when
  the game closes brings the launcher back when the game ends, crashes included.
- **Status at a glance:** The dot beside Play is green when Roblox and Nightcap are up to date, orange when an
  update is out and red when the game can't start. When everything is current, both versions sit under Ready
  to play.
- **Play time and server cities:** Servers shows the time you've spent in each game and, with Server location
  on, the city of each server. Count play time turns the timer off, Servers kept at 0 keeps no history at all,
  and Clear history can be undone until the launcher closes.
- **Same look on every desktop:** The launcher draws its own title bar; Use the system title bar in Launcher
  settings brings back your desktop's. Corner rounding and Opacity shape the window, and Text size scales it
  from 80 to 160 percent.
- **Your colors or ours:** The launcher is dark grey with a purple accent. Use your desktop's colors switches
  it to your desktop's light or dark mode and accent, right away.

### Settings

- **Every setting in one place:** Pages for Game, Graphics, VR, Visuals, Sounds, Network, Discord, FFlags and
  System sit in the launcher's sidebar, with headings in the longer pages and subsections in the longer cards.
  Ctrl+F searches every setting and FFlag, marks the matches and lets the keyboard do the rest.
- **FFlag editor:** Each flag has a description, dropped flags are marked, and sets of flags save as presets.
- **Changes without a restart:** The running game picks up the stick deadzone, memory limit, sharpening, the
  VR frame rate limit, hand pose, hand tilt and world scale, the window title and Discord's text, images and
  join button as soon as you change them.
- **Themes:** Light, dark and system themes stay in step with the in-game choice.

### Customization

- **Skies, fonts and textures:** Import custom sky packs and fonts, and replace textures.
- **Cursors and sounds:** Pick your own Arrow, Pointer and Text cursors (PNG, up to 256×256) in Settings >
  Visuals, and your own Death, Jump, Landing, Footsteps, Falling, Swimming, Getting up and Splash sounds (OGG
  Vorbis, MP3 or WAV, up to 8 MiB) in Settings > Sounds. Files are checked by content, so AAC is refused even
  when renamed to .mp3. System cursor, when on, takes the place of picked cursors.
- **App icons:** Choose Nightcap's app icon in Settings, outside the Flatpak.

### Online

- **Join from the website:** Settings > System > Roblox links makes Nightcap the app for `roblox-player:` and
  `roblox:` links, so a website join starts the game, and shows which app has them otherwise. The Flatpak
  names the `flatpak override` command that lets it change your default apps, with a copy button.
- **Discord presence:** Discord shows the game you're playing, with a join button for public servers.
- **Fleasion:** Use Fleasion through a proxy or the hosts file.
- **Your own CA bundle:** Roblox trusts the CA bundle set in Settings on top of the system CAs, so mitmproxy
  and similar proxies work without Fleasion instead of showing a Connection Error. With Fleasion on, the
  bundle adds to the system CAs rather than replacing them.

### Updates and install

- **Roblox kept current:** Nightcap downloads and updates Roblox for you, and rolls back to the last build
  that worked.
- **Nightcap updates itself:** Update from Settings > System. An AppImage is replaced in place and the old one
  kept as `<name>.previous`; the Arch, DEB and Fedora RPM packages install through your desktop's password
  prompt. A Flatpak install shows the command that updates it, and Nix and AUR installs say how to update
  them. Downloads are checked against a SHA256SUMS signed with the release key built into Nightcap.
- **Every package format:** AppImage, Arch, DEB, RPM and Flatpak packages, and a Nix flake with prebuilt
  releases in a Cachix cache.
- **One-line install:** The install script picks what fits your system, checks the signed release, and asks
  whether Nightcap should open Roblox's Play buttons from the website.
  `nightcap --add-to-app-menu --open-roblox-links` does the same from the command line.
- **AppImage in the app menu:** On its first run the AppImage offers to add itself to the app menu, where it
  also opens Roblox links unless another app already does. The entry follows a moved AppImage, goes away with
  a deleted one or once a Nightcap Mac package is installed, and can be turned off in Settings > System.
