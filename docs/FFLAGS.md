# FFlags

How Nightcap passes Roblox's hidden client settings (fast flags) to the Mac client, and which ones it sets itself.

- [Set a flag](#set-a-flag)
- [File rules](#file-rules)
- [What Nightcap adds](#what-nightcap-adds)
- [The editor](#the-editor)
- [Presets](#presets)
- [Limits](#limits)

## Set a flag

Open the FFlags tab in Settings, or edit `~/.config/nightcap/fflags.json`:

```json
{
  "DFIntTaskSchedulerTargetFps": 144,
  "FFlagDebugDisplayFPS": true,
  "FStringExample": "text"
}
```

Flags apply on the next launch. Names are the client's own, prefix included
(`FFlag`, `DFFlag`, `FInt`, `DFInt`, `FString`, `DFString`, `FLog`). Roblox
renames and removes flags between builds, and the client ignores a name it
does not know; Nightcap does not check that a flag exists.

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

The merged result is written to `~/.local/state/nightcap/ClientAppSettings.json`
and shown to the client as its `Contents/MacOS/ClientSettings/ClientAppSettings.json`.
The installed bundle is not modified. Applied in this order:

1. **Your file.**
2. **Frame rate**, when `graphics.frame_rate_limit` is set. Nightcap sets
   `FFlagGameBasicSettingsFramerateCap5` to `True` and
   `DFIntTaskSchedulerTargetFps` to the limit. A different value for
   `DFIntTaskSchedulerTargetFps` in your file is an error, not a silent
   override. Limits above 240 and `unlimited` go to the client's
   `GlobalBasicSettings_13.xml` as `FramerateCap` instead. For a limit up
   to 240, `FramerateCap` is set to the client menu's nearest cap at or
   above it (60, 120, 144, 160, 165, 180, 200 or 240).
3. **Fleasion**, when enabled. `FFlagAssetProviderUseAssetDeliveryV3` and
   `DFFlagHttpUseEmbeddedCaCerts` are set to `False` **unless your file sets
   them**.
4. **Privacy policy, forced.** Backtrace and Sentry crash, error and log upload
   flags (both `F` and `DF` prefixes, 27 names) are set to off, and
   `DFFlagVoiceChatSkipPermissionCheckForTests` and
   `FFlagVoiceChatSkipPermissionCheckForTests` to `False`. Your file cannot
   override these.
5. **Client updates, forced.** `FFlagDebugDisableAppUpdateChecks2` is set to
   `True` and `EnableMacBackgroundAppUpdate` to `False` (both prefixes), so
   the client never offers or downloads its own update; `nightcap-updater`
   installs new versions. Your file cannot override these.
6. **Theme.** `appearance.theme: light` or `dark` sets `ForceTheme` inside the
   `FStringAppConfigurationOverrideAppPolicy` payload, unless your file already
   sets that flag.

`NIGHTCAP_CLIENT_SETTINGS_OVERRIDES_JSON`, an environment override in Nightcap
0.x, is not read; the variable is only removed from helper programs'
environments.

## The editor

The FFlags tab lists 26 known flags in four groups: Graphics, Performance,
Menus and sound, and Usage stats. Each row shows the flag's name and what it
does.

- **Your flags** sits at the top and holds any flag you add by name. "Edit as
  text" opens the whole preset as JSON.
- A known flag is a switch, a number, or a choice. "Roblox default" means the
  flag is not sent.
- Switching a flag off keeps its value. A flag Roblox no longer has is marked
  and does nothing.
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

## Limits

- Flags are not validated against the installed build.
- Roblox may change what a flag does at any time.
- Hand edits to `ClientAppSettings.json` in the state folder are overwritten at
  each launch.
