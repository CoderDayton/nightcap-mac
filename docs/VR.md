# VR

How Nightcap plays Roblox in an OpenXR headset, and every setting that changes it.

VR is off in this version: the game always starts on the desktop, and the settings below have no effect.

- [What it needs](#what-it-needs)
- [Turning it on](#turning-it-on)
- [Settings](#settings)
- [Controls](#controls)
- [The VR app](#the-vr-app)
- [How it works](#how-it-works)
- [Testing without a headset](#testing-without-a-headset)
- [Limits](#limits)

## What it needs

- An OpenXR runtime with Vulkan support (`XR_KHR_vulkan_enable2`): SteamVR,
  Monado, WiVRn or ALVR.
- The OpenXR loader, `libopenxr_loader.so.1` (`openxr` on Arch, Fedora and
  Flathub, `libopenxr-loader1` on Debian and Ubuntu). Nightcap loads it only
  when VR is on, so a missing loader never stops a desktop launch.
- The Metal renderer, which is the default. `NIGHTCAP_METAL=0` turns VR off.
- In the Flatpak, a runtime the sandbox can reach: the Flathub WiVRn
  (`io.github.wivrn.wivrn`) or SteamVR. Monado and WiVRn installed as system
  packages keep their libraries in the host's `/usr`, which the sandbox cannot
  load; use the native package for those.
- A GPU that can draw the game twice per frame at the headset's refresh rate.
  The runtime picks the GPU; when it differs from the one Nightcap would pick,
  the runtime's wins and the log says so.

## Turning it on

**Play in VR** at the bottom of the launcher starts the game in the
headset once (`--vr`), whatever the mode. **Play** follows the mode. Play in
VR is greyed out when no OpenXR runtime is set up, and its tooltip says what
is missing: for example, Monado installed but not the active runtime, which
**OpenXR runtime** on the VR page fixes. The check only looks for the
runtime's files, so a headset that is switched off still counts.

To choose for every launch, set **VR** on the VR page, or `vr.mode` in
`config.yaml`:

| Mode | What happens at launch |
|---|---|
| `off` (default) | No OpenXR, no change to the client |
| `on` | Starts in the headset. When the runtime or headset is missing, the log names the step that failed and the game starts on the desktop |
| `auto` | Asks the active runtime for a headset, with a 2 s limit. Starts in the headset when one answers, on the desktop otherwise. Never starts a runtime |

`--vr` and `--no-vr` set the mode for one launch. A flag beats `NIGHTCAP_VR`,
which beats `config.yaml`. The mode is fixed for the session.

When the runtime ends the session (you quit from its menu, or take the headset
off and it stops the app), the game returns to the desktop window and keeps
running. When the runtime starts the session again, the game goes back into
the headset.

## Settings

Every setting applies at the next launch.

| Key | Default | Environment variable | Notes |
|---|---|---|---|
| `vr.mode` | `off` | `NIGHTCAP_VR` | `off`, `on` or `auto`; see above. The old `vr.enabled: true` means `on` |
| `vr.runtime` | `auto` | `NIGHTCAP_VR_RUNTIME` | `auto` (the system's active runtime), `steamvr`, `monado`, `wivrn` (also the Flathub WiVRn), or a path to a runtime manifest. `XR_RUNTIME_JSON` in the environment always wins |
| `vr.render_scale` | `100` | `NIGHTCAP_VR_RENDER_SCALE` | eye image size as a percentage of the runtime's recommended size, per axis, 25 to 200 |
| `vr.frame_rate_limit` | unset | `NIGHTCAP_VR_FRAME_RATE_LIMIT` | a positive integer caps frames sent to the headset; anything else lets the headset pace them |
| `vr.hand_pose` | `aim` | `NIGHTCAP_VR_HAND_POSE` | `aim` (along the pointing direction) or `grip` (the palm) |
| `vr.hand_pitch` | `0` | `NIGHTCAP_VR_HAND_PITCH` | degrees added to the 20° Roblox already tilts the hands by, -90 to 90 |
| `vr.world_scale` | `100` | `NIGHTCAP_VR_WORLD_SCALE` | percent; above 100 makes you larger in the world, 25 to 400 |
| `vr.srgb` | `auto` | `NIGHTCAP_VR_SRGB` | `auto` uses sRGB eye images except on SteamVR; `on` or `off` forces it. Change it when the headset image looks too dark or washed out |
| `vr.spatial_toolbar` | `true` | `NIGHTCAP_VR_SPATIAL_TOOLBAR` | turns on Roblox's floating VR toolbar (`FFlagLuaAppIECVREnabled8`, `FFlagEnableUIManagerPackgify8`, `FFlagSpatialUIEnableDrag`). A value for any of them in `fflags.json` wins |

`NIGHTCAP_VR_PERF=1` logs a `[perf] vr:` line every 5 s: frames per second
sent to the headset, the average time the client waits for the headset each
frame, and the time spent recording the eye copy.

## Controls

The controllers appear to Roblox as one gamepad, the way Roblox maps every VR
headset:

| Controller | Roblox input |
|---|---|
| Left thumbstick, click | Thumbstick1, ButtonL3 |
| Right thumbstick, click | Thumbstick2, ButtonR3 |
| Left trigger, grip | ButtonL2, ButtonL1 (both analog) |
| Right trigger, grip | ButtonR2, ButtonR1 (both analog) |
| A, B | ButtonA, ButtonB |
| X, Y | ButtonX, ButtonY |
| Left menu | ButtonStart |
| Right menu | ButtonSelect |

Bindings are suggested for Valve Index, Oculus Touch, HTC Vive, Windows Mixed
Reality, the Khronos simple controller, and hand tracking where the runtime
offers `XR_EXT_hand_interaction`. Runtimes let you rebind them. Vibration
goes to the matching hand. **Recenter** in Roblox's VR menu moves the play
area's center to where you stand and turns it to face where you look. Each
session starts that way, so you begin at your avatar.

## The VR app

In the headset, the menus around a game are Roblox's VR app: you stand in its
VR home, a night landscape with your avatar, and point at the panels in front
of you. The side panel behind the hamburger button is off, because the VR
pointer cannot use it; its entries are on the **More** page.

Nightcap sets this up for each VR launch and leaves the files of the installed
client unchanged:

- the client's scripts are told they run in the VR app;
- the client opens the VR home it ships (`places/Maquettes.rbxl`) in place of
  the flat app's scene;
- the client is told to apply the flags below, which it otherwise ignores.

| Flag | Value | Effect |
|---|---|---|
| `FFlagFixVRAvatarPlacement` | `True` | the Avatar page puts your avatar ahead of you at head height |
| `FFlagSlowDownRendering` | `False` | startup renders continuously, so head tracking keeps up |
| `FFlagDebugDisableDRS` | `True` | the eyes render at full size |
| `FFlagVRHaptics` | `True` | controller vibration |
| `FFlagEnableFlyoutSidePanel15`, `FFlagEnableFlyoutOnNavRail` | `False` | no side panel |

A value you set for one of these in `fflags.json` wins. The same goes for the
three toolbar flags under [Settings](#settings).

Nightcap also adds to `FStringAppConfigurationOverrideAppPolicy`. The frame
throttle and the side panel are always off there. The More page gets the
entries of Roblox's default policy, unless your own policy lists its entries.
The rest of your policy is kept.

When a client update moves the code Nightcap looks for, the log names what was
skipped (`VR app build` or `VR flags`) and that part keeps the client's own
behavior.

## How it works

The Mac client has VR built in: VRService, a two-eye renderer and a debug
headset it uses for testing. Nightcap turns that debug headset into a real
one. It feeds it head and hand poses, eye positions and controller input from
OpenXR, sizes its eye images to the headset, and copies those images into the
runtime's swapchains on the GPU, in the same submission as the frame.

The game's window shows the left eye, letterboxed to the window's size. It
never holds the headset back: when the monitor is slower than the headset,
the window skips frames instead.

## Testing without a headset

`tools/vr-sim` runs Monado as a simulated headset in a window that shows both
eyes, with a head and two controllers you drive with keyboard and mouse. It
prints the controls when it starts:

```sh
tools/vr-sim
```

Then set **OpenXR runtime** to **Monado** and click **Play in VR**, or run
`nightcap --vr` with `NIGHTCAP_VR_RUNTIME=monado`. Ctrl+C in the script's
terminal stops Monado. The window goes through XWayland.

For a run with no window at all, such as on a machine without a display:

```sh
XRT_COMPOSITOR_NULL=1 monado-service
```

The developer tests that need a runtime run with `NIGHTCAP_TEST_XR=1`; see
[CONTRIBUTING.md](../CONTRIBUTING.md).

## Limits

- **Performance.** Each frame is drawn twice at the headset's resolution and
  refresh rate. That is far beyond the low-end hardware Nightcap otherwise
  targets.
- **Games.** Roblox decides what VR looks like in each game. Games built
  without VR in mind can have menus or cameras that do not suit a headset.
- **Field of view.** Roblox draws both eyes with one projection mirrored
  between them and no per-eye rotation. Nightcap asks for the wider of the
  two eyes' angles on each side, so the image covers the whole view, and
  tells the runtime exactly what was drawn so it corrects for canted displays
  (Valve Index, Pimax). On those, part of each eye image is drawn and never
  shown.
- **Anti-aliasing.** Roblox renders the eyes without it.
