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
| Host libSystem and a Mach-O libc++ | Done; RobloxPlayer has 605 unbound imports left, in frameworks, libobjc, libresolv and libbsm |
| Foundation, AppKit, Metal/OpenGL | Planned; see `docs/MAC_LAYER_MAP.md` |

## Layout

```text
include/nightcap/   public headers, by module
src/macho/          Mach-O parser (Nightcap::MachO)
src/loader/         dyld-style loader (Nightcap::Loader)
tools/              nightcap-macho-inspect, nightcap-loader-probe
tests/              GoogleTest suites and Mach-O fixtures
cmake/              shared build settings
docs/               design notes and the client's needs map
carryover/          Nightcap 0.x code kept for porting; not built
```

## Building

Needs CMake 3.24+, Ninja, a C++23 compiler and GoogleTest. The Mach-O test
fixtures also need `clang` and `ld64.lld`; without them those tests skip.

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
build/tools/loader-probe/nightcap-loader-probe [--list] /path/to/RobloxPlayer
```

## Credits

Ported from [Nightcap](https://github.com/CoderDayton/nightcap), which is a fork of
[Mocktail](https://github.com/komaruworld/mocktail). Code taken from them keeps
its Apache 2.0 license and copyright notices; see `LICENSE`. Files changed from
Nightcap say so in their header.
