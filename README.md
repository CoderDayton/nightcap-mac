<div align="center">
  <img src="packaging/io.github.CoderDayton.nightcap-next.svg" alt="Nightcap" width="128">

# Nightcap 1.0 (nightcap-next)

</div>

Runs Roblox's macOS client on Linux through Nightcap's own Darwin
compatibility layer. macOS and Linux share the x86-64 System V calling
convention, so the client's code runs natively; the layer loads its Mach-O
images and supplies the system libraries and frameworks it imports.

Early development. `nightcap` downloads Roblox's Mac client, loads it, signs
in and joins games, drawn through Metal on Vulkan (OpenGL with
`NIGHTCAP_METAL=0`).

## Status

| Milestone | State |
|---|---|
| Mach-O parsing: headers, load commands, symbols, rebases, binds, exports | Done; matches `llvm-objdump` on RobloxPlayer |
| Loader: segments, fixups, imports, weak coalescing, thread-locals, initializers | Done; loads RobloxPlayer with libmimalloc and libc++ in about 60 ms (Debug build) |
| Host libSystem | Done; covers every libSystem import RobloxPlayer has |
| Mach-O libc++ (LLVM 23.1.4, with libc++abi and libunwind) | Done; exports all 380 symbols the client takes from it, and C++ exceptions unwind |
| Objective-C runtime (libobjc) | Done, with tagged pointers and `forwardInvocation:`; all 63 of RobloxPlayer's classes realize; see `docs/DARWIN_LIBOBJC.md` |
| Foundation core | Done: strings, numbers, collections, data, JSON, errors, locks, `NSInvocation`, `NSURL`, `NSBundle`, run loops, URL loading over libcurl, cookies, `NSTask`, `NSFileHandle`, `NSOperationQueue`; see `docs/DARWIN_FOUNDATION.md` |
| CoreFoundation | Done: all 111 imports, toll-free bridged over Foundation |
| OpenGL | Done: every `gl` function the client imports or looks up forwards to the host driver through the context AppKit made current; see `docs/DARWIN_APPKIT.md` |
| CoreGraphics, IOKit, SystemConfiguration | Done for what the client calls: one 1920x1080 display and inert input events; no HID devices; a registry holding the platform expert (per-launch UUID and serial) and the display's video memory; battery power sources from sysfs; reachability from the default route |
| Carbon, CoreServices | Done: keyboard queries; uniform types, `UCKeyTranslate` and FSEvents over inotify; see `docs/DARWIN_APPKIT.md` |
| AppKit | Done on SDL3: windows, views, events, nib loading, `NSOpenGLContext`; controls store state and draw nothing; see `docs/DARWIN_APPKIT.md` |
| `nightcap` | Loads RobloxPlayer with no unbound imports, signs in and joins games; brings the saved settings, FPS/ping/location overlay, Discord presence and texture overrides to the client |
| Updater | Done: `nightcap-updater` downloads the Mac client zip, checks it and keeps the builds under `~/.local/share/nightcap/payloads/`; a build not in `config/roblox_compatibility.json` must pass two test launches first |
| Settings | Done (`nightcap --settings`), with the FFlag editor; what each row drives is in `docs/CARRYOVER_PORT.md` |
| Metal | Default renderer, on Vulkan 1.3 with VMA; the client's AIR shaders translate to SPIR-V through the system LLVM; see `docs/DARWIN_METAL.md` |

## Layout

```text
include/nightcap/   public headers, by module
src/macho/          Mach-O parser (Nightcap::MachO)
src/loader/         dyld-style loader (Nightcap::Loader)
src/darwin/         Darwin layer (Nightcap::Darwin): libSystem, libobjc, Foundation,
                    CoreFoundation, AppKit (appkit/), Metal binding; generated/ is
                    darwin-gen output
src/metal/          Metal objects on Vulkan (Nightcap::Metal)
src/air/            AIR shaders to SPIR-V (Nightcap::Air)
src/config/         config.yaml and fflags.json
src/runtime/        paths, session log, instance lock, helper launchers, command
                    line, support bundles, system proxy, notifications
src/platform/       SDL side: events, key codes, clipboard, displays, gamepads
src/window/         SDL window host under AppKit
src/graphics/       present-mode policy, Vulkan device and swapchain, overlay
                    compositor, texture overrides
src/audio/          SDL audio under CoreAudio
src/webview/        WebKitGTK helper behind WKWebView
src/session/        game events from the client log, server-info overlay, Discord
src/update/         updater for Roblox's Mac client zip
src/ui/             libadwaita Settings window and failure dialog
tools/              nightcap, nightcap-updater, nightcap-macho-inspect,
                    nightcap-loader-probe, nightcap-darwin-tbd, darwin-gen
                    (derives libSystem's ABI from Apple's headers)
config/             client builds checked to work
tests/              GoogleTest suites and Mach-O fixtures
cmake/              shared build settings
docs/               design notes and the client's needs map
```

## Building

Needs CMake 3.24+, Ninja, a C++23 compiler and GoogleTest. The Mach-O test
fixtures also need `clang` and `ld64.lld`; without them those tests skip.
Metal is built when the Vulkan loader, SDL3 and VulkanMemoryAllocator are
found; its shaders need the system's shared LLVM library, version 22 or
newer. Texture overrides
need libpng.

The Mach-O libc++ also needs `clang++` (22 or newer) and Python 3.11. The
first configure uses `git` to fetch Apple's open-source headers into
`~/.cache/nightcap/apple-oss` and a sparse LLVM 23.1.4 checkout into
`~/.cache/nightcap-llvm/src`; later configures work offline. Packagers can
provide both instead: `NIGHTCAP_APPLE_OSS` names a folder of the unpacked
Apple releases, one per tag, and `-DNIGHTCAP_LLVM_SOURCE_DIR` the unpacked
llvm-project 23.1.4 release (any other version stops configure). Without
network or these tools, configure still succeeds and skips libc++ and its
tests. Pass `-DNIGHTCAP_BUILD_LIBCXX=OFF` to
skip it on purpose. The built dylib lands in `build/darwin-root/usr/lib`.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build
```

To check the parser against real binaries, pass them to the objdump
cross-check:

```sh
cmake -B build -DNIGHTCAP_MACHO_SAMPLES="/path/to/RobloxPlayer;/path/to/libmimalloc.3.dylib"
```

To see what a client build still needs, load it without running it:

```sh
build/tools/loader-probe/nightcap-loader-probe [--list] --system-root build/darwin-root /path/to/RobloxPlayer
```

`--system-root` points `/usr/lib` imports at the built libc++.

To run a client build (use a throwaway `XDG_*` set and a memory limit):

```sh
build/tools/run/nightcap [--continue] [--headless] --system-root build/darwin-root /path/to/RobloxPlayer
```

With no executable, `nightcap` updates and runs the installed client, and
`nightcap --settings` opens Settings. `nightcap <roblox-player: link>`
opens a join link from the website in the running client, or starts one; the
desktop entry registers it for `roblox-player:` and `roblox:`. `nightcap-updater`
(`update|check-latest|verify-current|status|rollback`) manages the installed
client. Settings and the failure dialog are libadwaita programs
(`-DNIGHTCAP_UI=AUTO|ON|OFF`).

`--continue` logs unbound calls and returns 0 instead of aborting; `--headless`
skips the SDL window system; `--graphics opengl` is `NIGHTCAP_METAL=0`
(`nightcap --help` lists the rest). A session that crashes or exits with an
error writes a support bundle under `~/.local/state/nightcap/support/`, the
runtime, payload and allowlisted log lines with links and URLs left out
(`NIGHTCAP_DISABLE_SUPPORT_BUNDLE=1` turns it off). AppKit uses SDL3 when CMake finds it
(`-DNIGHTCAP_SDL=AUTO|ON|OFF`); without it only the headless backend exists.
URL loading uses libcurl when found (`-DNIGHTCAP_CURL=AUTO|ON|OFF`), so the
client makes real, unauthenticated requests to Roblox. The client's in-app
browser opens in `nightcap_webview_helper`, a WebKitGTK window
(`-DNIGHTCAP_WEBVIEW=AUTO|ON|OFF`). The camera stays off unless
`NIGHTCAP_CAMERA=1` is set. Mach-O children such as
RobloxCrashHandler run through `nightcap` again. After loading,
`tools/run/client_patches.cc` applies guarded binary patches: each one finds
its code by byte pattern and is skipped when the pattern is missing:

- Crashpad's crash-reporter setup becomes an inert handle, since Mach IPC
  does not cross processes.
- The client is told it has no updater, so it skips its version check and
  never starts RobloxPlayerInstaller to replace its own bundle; Nightcap's
  updater owns client versions.
- The client's own Mac title strip stays off, so the desktop's title bar is
  the only one.
- A hook on the QUIC connection's round-trip time feeds the overlay's ping.
- With a custom sky set in Settings, a hook on the client's sky loads makes
  every sky, a game's own included, draw it.

## Packages

The Makefile wraps the usual steps (`make help` lists them):

```sh
make build           # Release build in build-rel/
sudo make install    # into /usr; make uninstall removes it
make test            # Debug build in build/, then ctest
```

`make install` refuses a prefix under your home folder, because 1.0's
desktop entry would replace Nightcap 0.x's.

`cmake --install` puts `nightcap` and `nightcap-updater` in `bin/`, the
helpers and the client's libc++ under `lib/nightcap/`, and the desktop entry,
metainfo and icons under `share/`. The Arch, Flatpak and Nix packages build
from pinned LLVM and Apple sources, without the network:

- AppImage: `packaging/appimage/package.sh --build-dir DIR --appimage FILE`
  bundles a Release build configured with `-DCMAKE_INSTALL_PREFIX=/usr`
  through quick-sharun.
- Arch: `makepkg` in `packaging/arch/` builds the current checkout into a
  `/usr` package.
- Flatpak: `flatpak-builder` with
  `packaging/flatpak/io.github.CoderDayton.nightcap-next.json` (GNOME 50
  runtime, LLVM 22 SDK extension). The sandbox gets all devices, for gamepads
  and the camera. It installs beside the 0.x Flatpak
  (`io.github.CoderDayton.nightcap`) and doesn't see its settings.
- Nix: `nix build` from `flake.nix` (`packaging/nix/package.nix`); not yet
  tested.

## Credits

Ported from [Nightcap](https://github.com/CoderDayton/nightcap), which is a fork of
[Mocktail](https://github.com/komaruworld/mocktail). Code taken from them keeps
its Apache 2.0 license and copyright notices; see `LICENSE`. Files changed from
Nightcap say so in their header.
