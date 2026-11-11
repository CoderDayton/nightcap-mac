# Nightcap 1.0 (nightcap-next)

Runs Roblox's macOS client on Linux through Nightcap's own Darwin
compatibility layer. macOS and Linux share the x86-64 System V calling
convention, so the client's code runs natively; the layer loads its Mach-O
images and supplies the system libraries and frameworks it imports.

Early development. `nightcap-run` loads RobloxPlayer, runs its `main`, loads its
nib and runs the app delegate's launch code. It does not reach a window yet.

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
| CoreGraphics, IOKit, SystemConfiguration | Done for what the client calls: one 1920x1080 display and inert input events; no HID devices, a registry holding only the platform expert (per-launch UUID and serial) and battery power sources from sysfs; reachability from the default route |
| Carbon, CoreServices | Done: keyboard queries; uniform types, `UCKeyTranslate` and FSEvents over inotify; see `docs/DARWIN_APPKIT.md` |
| AppKit | Done on SDL3: windows, views, events, nib loading, `NSOpenGLContext`; controls store state and draw nothing; see `docs/DARWIN_APPKIT.md` |
| `nightcap-run` | Loads RobloxPlayer's nib and runs its launch code, the update check and the mimalloc check; with a window it creates the GL 3.2 context, passes the client's graphics init and draws the Luau app's sign-in screen; 149 imports are still unbound (176 in `nightcap-loader-probe`, which does not stand in for missing classes), most in CoreVideo, VideoToolbox, CoreMedia and the audio frameworks |
| OpenGL, Metal, audio, video, networking | Planned; see `docs/MAC_LAYER_MAP.md` |

## Layout

```text
include/nightcap/   public headers, by module
src/macho/          Mach-O parser (Nightcap::MachO)
src/loader/         dyld-style loader (Nightcap::Loader)
src/darwin/         Darwin layer (Nightcap::Darwin): libSystem, libobjc, Foundation,
                    CoreFoundation, AppKit (appkit/); generated/ is darwin-gen output
tools/              nightcap-run, nightcap-macho-inspect, nightcap-loader-probe,
                    nightcap-darwin-tbd, darwin-gen (derives libSystem's ABI from
                    Apple's headers)
tests/              GoogleTest suites and Mach-O fixtures
cmake/              shared build settings
docs/               design notes and the client's needs map
```

## Building

Needs CMake 3.24+, Ninja, a C++23 compiler and GoogleTest. The Mach-O test
fixtures also need `clang` and `ld64.lld`; without them those tests skip.

The Mach-O libc++ also needs `clang++`, `git` and Python 3.11. The first
configure fetches Apple's open-source headers into `~/.cache/nightcap/apple-oss`
and a sparse LLVM 23.1.4 checkout into `~/.cache/nightcap-llvm/src`; later
configures work offline. Without network or these tools, configure still
succeeds and skips libc++ and its tests. Pass `-DNIGHTCAP_BUILD_LIBCXX=OFF` to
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
build/tools/run/nightcap-run [--continue] [--headless] --system-root build/darwin-root /path/to/RobloxPlayer
```

`--continue` logs unbound calls and returns 0 instead of aborting; `--headless`
skips the SDL window system. AppKit uses SDL3 when CMake finds it
(`-DNIGHTCAP_SDL=AUTO|ON|OFF`); without it only the headless backend exists.
URL loading uses libcurl when found (`-DNIGHTCAP_CURL=AUTO|ON|OFF`), so the
client makes real, unauthenticated requests to Roblox. The client's in-app
browser opens in `nightcap_webview_helper`, a WebKitGTK window
(`-DNIGHTCAP_WEBVIEW=AUTO|ON|OFF`). The camera stays off unless
`NIGHTCAP_CAMERA=1` is set. Mach-O children such as
RobloxCrashHandler run through `nightcap-run` again. After loading,
`tools/run/client_patches.cc` applies guarded binary patches to known
executables: each one checks the expected bytes first and is skipped on a
mismatch. One replaces Crashpad's crash-reporter setup with an inert handle,
since Mach IPC does not cross processes. The other tells the client it has no
updater, so it skips its version check and never starts RobloxPlayerInstaller
to replace its own bundle; Nightcap's updater owns client versions.

## Credits

Ported from [Nightcap](https://github.com/CoderDayton/nightcap), which is a fork of
[Mocktail](https://github.com/komaruworld/mocktail). Code taken from them keeps
its Apache 2.0 license and copyright notices; see `LICENSE`. Files changed from
Nightcap say so in their header. Files descended from Mocktail were modified by
Nightcap contributors; the git history is the record of those changes.
