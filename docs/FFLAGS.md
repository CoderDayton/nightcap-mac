# FFlags

The fast flags Roblox's Mac client applies, and how Nightcap passes them on.

- [Set a flag](#set-a-flag)
- [Studio](#studio)
- [Flags](#flags)
- [File rules](#file-rules)
- [What Nightcap adds](#what-nightcap-adds)
- [The editor](#the-editor)
- [Presets](#presets)

## Set a flag

Open the FFlags tab in Settings, or edit `~/.config/nightcap/fflags.json`:

```json
{
  "DFFlagTextureQualityOverrideEnabled": true,
  "DFIntTextureQualityOverride": 2
}
```

Flags apply on the next launch. The editor keeps integer flags (`FInt`, `DFInt`, `SFInt`) within 32 bits,
-2147483648 to 2147483647.

## Studio

Studio has its own file, `~/.config/nightcap/studio/fflags.json`, in the same format and under the same
[file rules](#file-rules). The game does not read it, and Studio does not read the game's. Your values take
precedence over the flags Nightcap sets for Studio, and the list below is the game's: Studio also takes others.
Flags apply the next time Studio starts.

## Flags

These are the flags the game applies.

### Performance

| Flag                                                                           | Values           | What it does                                                                                                  |
| ------------------------------------------------------------------------------ | ---------------- | ------------------------------------------------------------------------------------------------------------- |
| `DFIntDebugFRMQualityLevelOverride`                                            | 1 to 21          | Locks graphics quality, from 1 (fastest) to 21 (best). The in-game slider and automatic quality stop working. |
| `DFIntTextureQualityOverride` with `DFFlagTextureQualityOverrideEnabled: true` | 0 to 3           | Texture quality. Lower uses less video memory; 2 suits 4 GB graphics cards, 3 is full quality.                |
| `FIntFRMMaxGrassDistance`, `FIntFRMMinGrassDistance`                           | 0 and up         | How far away grass is drawn. 0 turns grass off.                                                               |
| `DFFlagDebugPauseVoxelizer`                                                    | `true`           | Stops lighting updates. Light and shadows can look wrong.                                                     |
| `DFIntCSGLevelOfDetailSwitchingDistance`                                       | Roblox uses 250  | How far away objects start losing detail. Lower is faster.                                                    |
| `DFIntCSGLevelOfDetailSwitchingDistanceL12`                                    | Roblox uses 500  | Distance for the second detail step.                                                                          |
| `DFIntCSGLevelOfDetailSwitchingDistanceL23`                                    | Roblox uses 2000 | Distance for the third detail step.                                                                           |
| `DFIntCSGLevelOfDetailSwitchingDistanceL34`                                    | Roblox uses 3000 | Distance for the last detail step.                                                                            |

### Look and feel

| Flag                                   | Values        | What it does                                                                                                               |
| -------------------------------------- | ------------- | -------------------------------------------------------------------------------------------------------------------------- |
| `FIntDebugForceMSAASamples`            | 1 (off), 2, 4 | Smooths jagged edges. Costs a little FPS. Without the flag Nightcap sets 1; `0` leaves the client's own choice, usually 4. |
| `FIntGrassMovementReducedMotionFactor` | 0             | Grass stops swaying.                                                                                                       |
| `FFlagDebugSkyGray`                    | `true`        | Replaces the sky with plain grey and hides the stars.                                                                      |
| `DFFlagDisableDPIScale`                | true, false   | `true` keeps the 3D world at full resolution. Menus still follow the desktop scale.                                        |

### Renderer

| Flag                             | Values | What it does                                                                                                                                   |
| -------------------------------- | ------ | ---------------------------------------------------------------------------------------------------------------------------------------------- |
| `FFlagDebugGraphicsPreferOpenGL` | `true` | Draws with OpenGL instead of Metal. Nightcap switches with it, as with `--graphics opengl`; an explicit `NIGHTCAP_METAL` or `--graphics` wins. |

The frame-rate cap is not a flag. Set `graphics.frame_rate_limit` in
[Configuration](CONFIGURATION.md#configyaml) and Nightcap writes it to the
client's saved `FramerateCap` setting.

## File rules

- The file must be a regular file (no symlink) of at most 1 MiB, holding one
  JSON object. An empty or blank file means no flags.
- A flag name may appear only once.
- Values are strings, booleans or integers. Anything else (a float, `null`, a
  list) stops the launch with "Nightcap could not apply your FFlags." and the
  file's error.
- Booleans are handed to the client as the strings `"True"` and `"False"`, as
  the client expects.

## What Nightcap adds

Your file is written to `~/.local/state/nightcap/ClientAppSettings.json` and
shown to the client as its `Contents/MacOS/ClientSettings/ClientAppSettings.json`.
The installed bundle is not modified.

Nightcap sets `FIntDebugForceMSAASamples` to 1, which turns MSAA off.
High-DPI rendering also sets `DFFlagDisableDPIScale` to `true` on desktop.
Your values take precedence.

Hand edits to `ClientAppSettings.json` in the state folder are overwritten at
each launch. `NIGHTCAP_CLIENT_SETTINGS_OVERRIDES_JSON`, an environment override
in Nightcap 0.x, is not read; the variable is only removed from helper
programs' environments.

## The editor

The FFlags tab lists the Performance and Look and feel flags above.

- **Your flags** sits at the top and holds any flag you add by name. "Edit as
  text" opens the whole preset as JSON.
- A flag is a switch, a number, or a choice. "Roblox default" means the flag
  is not sent.
- Switching a flag off keeps its value.
- Search finds flags by name or description, and "Show" narrows the list to
  flags turned on or changed. Groups fold.
- Changes are held until you apply or discard them, and the tab stays open
  until you do.

## Presets

The editor keeps named presets in `~/.config/nightcap/fflags-presets.json`:
a name, and a list of flags each with a value and an on/off switch. The active
preset is written to `fflags.json` whenever you apply it, so `fflags.json`
stays the file the launcher reads. On first use a preset called "My setup" is
made from the existing `fflags.json`. The menu beside the preset list makes,
duplicates, renames and deletes presets.
