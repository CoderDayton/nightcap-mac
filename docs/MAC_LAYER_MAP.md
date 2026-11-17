# Mac client: what our Darwin layer needs

Map of what RobloxPlayer (Mac, x86-64) needs from the OS, to scope our own
Darwin layer. Build: `version-2fc79d515be6449d` (0.746.0.7461264).

Raw data, regenerable with `~/.local/share/roblox-re/tools/mac_regen.sh`:
`~/.local/share/roblox-re/mac-version-2fc79d515be6449d/`

| Path | Contents |
|---|---|
| `native/imports/` | per-binary linked libs, bind tables, ObjC dump, selectors, RTTI type names |
| `native/needs/c_symbols.tsv` | each imported C symbol: library, func/data (heuristic), weak, where Rosemary has it |
| `native/needs/objc_classes.tsv` | each Apple class used, whether Roblox subclasses it |
| `native/needs/selectors_external.tsv` | selectors Roblox sends that it does not define itself (approximate) |
| `native/needs/protocols_adopted.tsv` | delegate protocols Roblox implements, so we must call into them |
| `native/exports/` | Ghidra `functions.tsv`, `strings.tsv` |
| `lua/app/` | decompiled Lua from the app's `.rbxm` files (42,003 scripts) |

The `rosemary_*` columns name the Rosemary crates that mention a symbol. They
point at prior art to study, not code to copy.

## Facts that shape the design

- **x86-64 only, so no CPU translation.** The main binary is a thin x86-64
  Mach-O. macOS and Linux use the same System V calling convention on x86-64,
  so Roblox's code runs directly and can call our functions directly.
- **Every OS access goes through imports.** The disassembly (26.1M lines) has
  no `syscall` instructions and no `%gs` accesses (Darwin's thread-local base).
  The layer is a Mach-O loader plus the symbols below; no syscall or segment
  register emulation is needed.
- **The surface is small.** 1,619 imported symbols from 36 libraries, plus
  120 Apple classes, 18 protocols and about 1,100 external selectors.
- **Stripped binary.** 290 symbols are left. Names come from 947 ObjC methods
  (with addresses), 18,505 C++ RTTI type names, and log strings.
- **No Hyperion/Byfron.** No packed or encrypted sections. See
  [Checks the client makes](#checks-the-client-makes) for what its `sysctl`,
  `task_info`, `proc_pidinfo` and DeviceCheck calls do.
- **OpenGL path is still there.** It links OpenGL.framework, uses
  `NSOpenGLContext`, ships `shaders_glsl3.pack`, and has
  `DebugGraphicsPreferOpenGL` / `DebugGraphicsDisableOpenGL` flags
  ("OpenGL 3.2 support or higher required"). Renderer choice
  (`FUN_1011adcb0`): Metal only if `MTLCreateSystemDefaultDevice()` returns a
  device, otherwise OpenGL. So a layer with no Metal device gets the GL
  renderer without any flag. Read from the code, not run.
- **Bundled code we load, not implement:** `libmimalloc.3.dylib` (via
  `@rpath`), and statically linked SDL3 (gamepads, `SDL3_RumbleMotor`),
  WebRTC (voice, camera), Crashpad, OpenTelemetry, boost.

## What to build, by area

Counts are for the main binary. "C" is imported C symbols; "cls" is ObjC classes.

### 1. Loader and runtime base

- Mach-O loader: segments, chained/opcode binds (bind, lazy-bind,
  weak-bind: 296 coalesced C++ weak symbols), rebases, `@rpath`, init funcs
  (`__mod_init_func` is 0x35df0 bytes, about 27k initializers), and Mach-O
  thread-local variables (`__thread_vars`, `_tlv_bootstrap`, `_tlv_atexit`).
  Nightcap's ELF linker (`third_party/mcpelauncher-linker`) is the closest
  thing we have.
- C++ runtime, `libc++` (380 C), and exceptions. Roblox uses exceptions
  heavily (`__gcc_except_tab` is 4.5 MB). Unwinding has to read Mach-O
  `__unwind_info`/`__eh_frame`, which the host's libgcc unwinder cannot.
  Rosemary loads Mach-O builds of libc++, libc++abi and libunwind from the
  MiniDarwin base (MIT) instead of mapping them onto host libraries
  (`crates/rosemary/src/cxxlib.rs`). Nightcap builds LLVM's libc++,
  libc++abi and libunwind as Mach-O itself (`docs/DARWIN_LIBSYSTEM.md`).
- Objective-C runtime, `libobjc` (34 C, 1 cls): `objc_msgSend` (+ `_stret`,
  `Super2`), class registration from `__objc_classlist`, categories,
  protocols, `NSSelectorFromString`, blocks (`_NSConcreteGlobalBlock`/`Stack`).
  Roblox defines 63 classes; 7 subclass AppKit/Foundation classes (`NSView`
  x3, `NSWindow`, `NSTextView`, `NSResponder`, `NSInputStream`), so our
  classes must be subclassable from guest code. Nightcap's runtime is built
  (`docs/DARWIN_LIBOBJC.md`); those 7 classes wait for the frameworks.

### 2. libSystem (547 C)

Most map onto the host libc. The work is where Darwin's types or constants
differ from glibc:

| Area | Count | Notes |
|---|---|---|
| libc (strings, stdio, locale, time) | ~90 | `FILE*` is Darwin's (`__stdoutp`, `__srget`, `__swbuf`); `_DefaultRuneLocale`, `___maskrune` |
| files and I/O | ~85 | `$INODE64` variants: Darwin `struct stat`/`statfs`/`dirent` layouts; `kqueue`/`kevent`; xattrs |
| threads and locks | ~63 | Darwin `pthread_*_t` sizes and static initializers differ from glibc; `os_unfair_lock`, `__ulock_wait/wake` |
| math | ~59 | direct to host libm |
| mach | ~46 | `mach_absolute_time`, ports, `task_info`, `thread_policy`, `bootstrap_look_up` |
| process and signals | ~39 | Darwin signal and errno numbers, `sigaction` layout, `posix_spawn*`, `sysctl`, `proc_pidinfo` |
| network | ~28 | BSD `sockaddr` has `sa_len`; `getaddrinfo`, `inet_*`, `if_*` |
| libdispatch | ~25 | queues, sources, groups, `dispatch_main_q` |
| dyld | ~8 | `dlopen`/`dlsym` from guest code, `_dyld_image_count`, `_NSGetExecutablePath` |
| other | ~100 | `uuid_generate`, `backtrace`, `arc4random`, `__stack_chk_guard`, compiler-rt (`__divti3`) |

Nightcap's bionic layer (`src/compat`, `include/compat/bionic_*`) solves the
same kind of problem for Android: struct translation, errno, pthread, sockets.

### 3. Window, input, app lifecycle

- AppKit (21 C, 29 cls): `NSApplication` run loop and delegate
  (`NSApplicationDelegate`), `NSWindow` + `NSWindowDelegate`, `NSView`
  subclasses (`RobloxOgreView` is the render view), `NSEvent` (keyboard, mouse,
  scroll, IME through `NSTextView`/`NSTextViewDelegate`), `NSCursor`,
  `NSTrackingArea`, `NSScreen`, `NSPasteboard`, `NSAlert`, open/save panels,
  `NSWorkspace`.
- Carbon (9 C): keyboard layout lookups.
- Nightcap's `src/window` (SDL window, pointer capture, cursor) maps here. The
  open Rosemary Roblox issues (cursor offset, scroll, mouse lock, doubled
  controller input) are all in this area.

### 4. Graphics

- Metal (2 C, 9 cls): device, command queues, render and compute pipelines,
  `newLibraryWithData:` and `newLibraryWithSource:`. The shaders are
  precompiled metallibs (AIR bitcode) in `shaders_metal_osx.pack`; see
  [Shader packs](#shader-packs).
  QuartzCore: `CAMetalLayer`, `CALayer`. IOSurface, CoreVideo (30 C).
  Rosemary backs Metal with Vulkan (`crates/metal`, 60k lines) and translates
  AIR/MSL to SPIR-V (`crates/metal_translate`, 32k lines). The largest piece.
- OpenGL (36 C) + `NSOpenGLContext`/`NSOpenGLPixelFormat`: 3.2 core profile.
  Maps to host GL through SDL. Probably the fastest route to a first frame.

### 5. Core frameworks

- Foundation core and CoreFoundation are built (`docs/DARWIN_FOUNDATION.md`);
  URL loading, archivers and `NSTask` remain. AppKit is built on SDL3
  (`docs/DARWIN_APPKIT.md`).
- CoreFoundation (103 C, 13 cls) and Foundation (18 C, 31 cls): strings,
  collections, run loop, `NSUserDefaults`, `NSBundle`, `NSFileManager`,
  `NSURLSession`/`NSURLConnection`, `NSJSONSerialization`,
  `NSKeyedArchiver`, `NSNotificationCenter`, `NSTask`, `NSThread`,
  `NSProcessInfo`, `NSHTTPCookieStorage`.
- CoreGraphics (25 C), CoreText (2 C), CoreServices (13 C), Security
  (10 C, keychain `SecItem*`), SystemConfiguration (18 C, reachability and
  proxies).

### 6. Audio, input devices, media

- CoreAudio (14 C), AudioToolbox (19 C), AudioUnit: output and voice input,
  AAC for video. Done on SDL audio and libavcodec (`docs/DARWIN_FOUNDATION.md`).
- IOKit (63 C): mostly HID for the bundled SDL3's joystick backend, plus
  power-source info and the display's `IOFBMemorySize` (OpenGL's VRAM budget).
  Done: no HID devices (`docs/DARWIN_LIBSYSTEM.md`). GameController (31 C, 7 cls) and ForceFeedback (13 C,
  done: no device), CoreHaptics (4 cls, done: rumble through SDL).
- VideoToolbox (31 C), CoreMedia (26 C), CoreVideo (30 C), AVFoundation (4 cls:
  camera capture): voice/video chat and video playback. The three C frameworks
  are done in software on libavcodec, and camera capture on SDL3's camera API
  (`docs/DARWIN_FOUNDATION.md`).

### 7. Optional frameworks

Done (`docs/DARWIN_FOUNDATION.md`): CoreML (5 cls) and Contacts (2 cls) answer
"unavailable"; WebKit (3 cls) shows `WKWebView` pages in the WebKitGTK helper;
UserNotifications (6 cls) posts desktop notifications.
Still weak imports bound to nil: DeviceCheck (1 cls), ServiceManagement
(1 cls), UniformTypeIdentifiers.

No imports are left unbound (`nightcap-loader-probe` on the
2fc79d515be6449d client: 0 symbols, 22 weak imports bound to nil).

## Suggested order

1. Loader + libSystem + libc++/unwind + ObjC runtime, enough to reach
   `main` and the first `NSApplication` calls. Log every unbound import.
2. CoreFoundation/Foundation core, AppKit window + events on SDL.
3. OpenGL renderer (`FFlagDebugGraphicsPreferOpenGL`), to get a first frame.
4. Networking (`NSURLSession`, sockets), audio, input devices.
5. Metal on Vulkan.
6. WebKit, video, haptics.

## Renderer selection

`FUN_1011adcb0` builds a list of renderer modes and uses the first:
D3D11 = 2, OpenGL = 4, Metal = 5, Vulkan = 6. Each `DebugGraphicsPrefer*`
flag that is set adds its mode first. Then Metal is added if
`FUN_102c41e52` (`DebugGraphicsDisableMetal` off and
`MTLCreateSystemDefaultDevice()` non-nil) is true, and OpenGL is always added
last. All the prefer flags default to false. The GL device
(`FUN_102c244a2`) needs OpenGL 3.2 or later and honours
`DebugGraphicsDisableOpenGL`.

## Checks the client makes

| What | Where | Purpose |
|---|---|---|
| `sysctl` `kern.proc.pid.<self>`, tests `P_TRACED` (0x800) | `FUN_102e69672`, `FUN_10181dcda` | debugger attached; used by asserts, hang detection, startup and shutdown. Report not traced |
| `sysctl` `kern.proc.all` + `kern.procargs2` | `FUN_102dfb5cf`, from `FUN_102dfba2f` | find processes by path, matched against its own bundle id (other Roblox instances) |
| `sysctl` `hw.memsize`, `hw.cpufrequency`, `vm.loadavg`, `hw.ncpu`, `hw.logicalcpu` | several | hardware stats and telemetry |
| `sysctl` with `en0` (likely the interface list) | `FUN_100a6d1a2` | probably the MAC address; not read in full |
| `task_info` flavors 5 and 22 | `FUN_1024f3bea`, `FUN_102dfb173`, `FUN_102dfd991` | memory use (`SystemUtilMonitoring`) |
| `proc_pidinfo` `PROC_PIDLISTFDS` | `FUN_102dfd60b` | open file count |
| `dlopen`/`dlsym` | OpenSSL DSO, OpenGL, LaunchServices, IOKit, CoreServices | optional symbols looked up at runtime; they must resolve through our dlsym |
| `DCDevice` `isSupported` / `generateTokenWithCompletionHandler:` | `FUN_10554ba04` | device-integrity token for the challenge flow (flag `RefactorPATAddDeviceCheck`) |
| machine ID upload | `-[RobloxPlayerAppDelegate uploadAndCheckMachineId]`, `FUN_1009ed600` | server-side machine ban check |

Device integrity: when `isSupported` is false the native call answers 500,
and the Lua (`DeviceIntegrityTokenChallenge`) completes the challenge with an
empty `redemptionToken`. The server decides what happens next, as with Play
Integrity on Android.

Machine ID: the client uploads an ID and logs "Machine is banned" or "Machine
is not banned". On a ban it shows "Roblox cannot startup. User code = 0x1."
What the ID is built from is not traced yet (`FUN_102dc4fa3`, the `en0`
MAC lookup is a candidate).

## Shader packs

`shaders_<api>.pack`, read by `FUN_104a0700e`, little-endian:

| Offset | Field |
|---|---|
| 0 | `RBXS` magic |
| 4 | u16 version, must be 11 |
| 6 | u16 variant count (1: `default`) |
| 8 | u16 FastFlag count (23) |
| 10 | u16 capability count (7) |
| 12 | u16 shader count (471) |
| 14 | u16 permutation record count (9,361) |
| 16 | u32, unknown |
| 20 | variants: 64-byte names |
| | shaders: 64-byte name + u32 |
| | FastFlags that select permutations: 64-byte names |
| | capabilities: 64-byte name + u8 id (`devShader`, `supportsHQ`, `supportsSHQ`, `supportsTextureMSAA`, `supportsCompute`, `isAppleGpu`, `isVR`) |
| | records, 64 bytes: 16-byte hash, u32 file offset, u32 size, more fields not decoded |
| | blobs |

The Mac pack has 2,283 unique blobs (records share them). Every one is a
12-byte header followed by a `MTLB` metallib, and they run to the end of the
file. No Metal source ships. So a Metal path has to translate AIR bitcode, as
Rosemary's `crates/metal_translate/src/air` does. The GL path uses
`shaders_glsl3.pack` instead.

## Delegates the layer must drive

- `RobloxPlayerAppDelegate` (`NSApplicationDelegate`, `NSWindowDelegate`):
  `applicationWillFinishLaunching:`, `applicationDidFinishLaunching:`,
  `application:openURLs:` (join links), activate/hide/terminate, and window
  miniaturize, full-screen and sheet callbacks.
- `RobloxOgreView` (`NSView`): the render view. Takes every mouse, key,
  scroll, magnify and touch event, plus `updateTrackingAreas`,
  `resetCursorRects` and key-window changes.
- `InputCapture`: mouse warp, cursor, full screen and title-bar height.
- `InputMethodHandler` (`NSTextView` subclass, `NSTextViewDelegate`): IME
  composition through `firstRectForCharacterRange:actualRange:` and
  selection callbacks.
- `RBXWindow` (`NSWindow`): overrides `canBecomeKeyWindow`.

## Open questions

- What the machine ID is built from.
- The rest of the shader record fields, and the 12-byte blob header.
- Whether GL 3.2 through `NSOpenGLContext` covers everything the GL renderer
  asks for (extensions, pixel format attributes).
