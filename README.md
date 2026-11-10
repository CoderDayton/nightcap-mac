# Nightcap 1.0 (nightcap-next)

Runs Roblox's macOS client on Linux through Nightcap's own Darwin
compatibility layer. macOS and Linux share the x86-64 System V calling
convention, so the client's code runs natively; the layer loads its Mach-O
images and supplies the system libraries and frameworks it imports.

Early development. Nothing runs the client yet.

## Status

| Milestone | State |
|---|---|
| Mach-O parsing: headers, load commands, symbols, rebases, binds, exports | Done; matches `llvm-objdump` on RobloxPlayer |
| Loader: segments, fixups, imports, weak coalescing, thread-locals, initializers | Done; loads RobloxPlayer in about 22 ms |
| Host libSystem | Done; covers every libSystem import RobloxPlayer has |
| Mach-O libc++ (LLVM 23.1.4, with libc++abi and libunwind) | Done; exports all 380 symbols the client takes from it, and C++ exceptions unwind |
| Objective-C runtime (libobjc) | Done, with tagged pointers and `forwardInvocation:`; 56 of RobloxPlayer's 63 classes realize, the other 7 wait for AppKit and the URL/archiving half of Foundation; see `docs/DARWIN_LIBOBJC.md` |
| Foundation core | Done: strings, numbers, collections, data, JSON, errors, locks, `NSInvocation`, `NSURL`, `NSBundle`, run loops; URL loading, archivers, `NSTask`, `NSPredicate` and `NSOperationQueue` are still missing; see `docs/DARWIN_FOUNDATION.md` |
| CoreFoundation | Done: all 111 imports, toll-free bridged over Foundation |
| AppKit | Done on SDL3: windows, views, events, nib loading, `NSOpenGLContext`; controls store state and draw nothing; see `docs/DARWIN_APPKIT.md` |
| `nightcap-run` | Loads RobloxPlayer's nib and runs its launch code; stops when Crashpad cannot spawn `RobloxCrashHandler`; 329 imports are still unbound, most in IOKit, OpenGL, CoreVideo and VideoToolbox |
| AppKit, Metal/OpenGL | Planned; see `docs/MAC_LAYER_MAP.md` |

## Layout

```text
include/nightcap/   public headers, by module
src/macho/          Mach-O parser (Nightcap::MachO)
src/loader/         dyld-style loader (Nightcap::Loader)
src/darwin/         host libSystem (Nightcap::Darwin); generated/ is darwin-gen output
tools/              nightcap-macho-inspect, nightcap-loader-probe, nightcap-darwin-tbd,
                    darwin-gen (derives libSystem's ABI from Apple's headers)
tests/              GoogleTest suites and Mach-O fixtures
cmake/              shared build settings
docs/               design notes and the client's needs map
carryover/          Nightcap 0.x code kept for porting; not built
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

## Credits

Ported from [Nightcap](https://github.com/CoderDayton/nightcap), which is a fork of
[Mocktail](https://github.com/komaruworld/mocktail). Code taken from them keeps
its Apache 2.0 license and copyright notices; see `LICENSE`. Files changed from
Nightcap say so in their header.
