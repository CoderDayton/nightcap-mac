# Contributing

Nightcap's Mac edition runs Roblox's macOS client on Linux through its own Darwin layer.
This page covers building, finding your way around the code, and the rules new
code follows.

## Build and test

```sh
make test          # Debug build in build/, then ctest
make build         # Release build in build-rel/
lefthook install   # once, for the pre-commit checks
```

`make help` lists the other targets. Run one test with
`ctest --test-dir build -R <name>` or `build/tests/darwin_test --gtest_filter='<pattern>'`.
Mach-O test fixtures need `clang` and `ld64.lld`; without them those tests skip.

> [!WARNING]
> Don't run `nightcap` or `nightcap-updater` against your real home folder
> while developing. Point `XDG_CONFIG_HOME`, `XDG_STATE_HOME`, `XDG_DATA_HOME`
> and `XDG_CACHE_HOME` at a throwaway folder, and never `cmake --install` into
> `~/.local`: it replaces your working Nightcap 0.x.

## Dependencies

Linux x86-64. You need:

- **Toolchain:** CMake 3.24+, Ninja, Git, pkg-config, a C++23 compiler, and
  Python 3.11+
- **Mach-O libc++ and shaders:** `clang++` 22+, `lld` 22+ (`ld64.lld`), and the
  LLVM 22+ shared library and headers
- **Graphics and window:** SDL 3.4+, SDL3_ttf, Vulkan headers and loader,
  VulkanMemoryAllocator, SPIRV-Headers, fontconfig, libpng
- **Runtime:** libcurl, OpenSSL, nlohmann-json, libyaml, libelf, minizip, zlib
- **Settings and dialogs:** Qt 6.8+ (Quick, Quick Controls, SVG) and Kirigami
- **Sign-in pages:** GTK4 and WebKitGTK 6.0
- **Tests:** GoogleTest
- **Optional:** FFmpeg (without it in-game video stays black), libsecret
  (without it the sign-in stays in a private file), GameMode

<details>
<summary>Arch Linux</summary>

```sh
sudo pacman -S --needed base-devel cmake ninja git pkgconf clang lld llvm \
  llvm-libs python nlohmann-json spirv-headers vulkan-headers \
  vulkan-memory-allocator vulkan-icd-loader sdl3 sdl3_ttf curl openssl \
  libyaml libpng libelf minizip fontconfig gtk4 webkitgtk-6.0 \
  qt6-declarative qt6-svg kirigami \
  libsecret ffmpeg gtest
```

</details>

## Where things are

| Folder | What it holds |
|---|---|
| `src/macho`, `src/loader` | the Mach-O parser and the dyld-style loader |
| `src/darwin` | the Darwin layer, one folder per Mac library (libsystem, objc, foundation, appkit, graphics) |
| `src/metal`, `src/air` | Metal on Vulkan, and the client's AIR shaders translated to SPIR-V |
| `src/window`, `src/platform`, `src/graphics` | the SDL window host, input, and the Vulkan device and swapchain |
| `src/update`, `src/config`, `src/session` | the client updater, settings and FFlags, the overlay and Discord |
| `src/settings`, `src/ui` | the Settings backend, and the Kirigami Settings app that also shows the failure, sign-in and update dialogs |
| `include/nightcap/<module>/`, `tests/`, `tools/` | public headers, GoogleTest tests, dev tools |

## Dev tools

| Tool | Use |
|---|---|
| `nightcap-loader-probe [--list] <exe>` | loads a client build without running it and lists the imports Nightcap doesn't bind yet |
| `nightcap-macho-inspect` | prints what the Mach-O parser sees (`--summary`, `--dylibs`, `--rebases`, `--binds`, `--exports`) |
| `nightcap --headless` | runs without SDL |

When the client calls a Mac function we don't implement, the probe names it,
and the fix goes in the matching folder under `src/darwin`.

## Debugging

- Log lines start with `[nightcap]` and go to stderr.
- `NIGHTCAP_MEMORY_REPORT=<seconds>` logs `[memory]` lines.
- A crash anywhere in a session, or a non-zero exit, leaves a support bundle
  in `~/.local/state/nightcap/support/`. With the session log off, no bundle
  is written.
- `NIGHTCAP_SDL_TEST=1 build/tests/darwin_test --gtest_filter='*Sdl*'` opens a
  real window. For GPU tests, set `VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation`.

## Code rules

New and rewritten files start with:

```cpp
// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later
```

- **Low-end hardware.** Design for a GTX 950, a 2-core Pentium and 8 GB of RAM.
  Budget new GPU and CPU work, and log its cost.
- **Comments** say why, not what.
- **Commits** look like `type(scope): imperative summary`, with type one of
  `feat`, `fix`, `update`, `refactor`, `perf`, `docs`, `test`, `chore`.

## First configure and offline builds

The first configure needs `git` and the network. It fetches Apple's open-source
headers into `~/.cache/nightcap/apple-oss` and LLVM 23.1.4 into
`~/.cache/nightcap-llvm/src`. Later configures work offline. Without network or
`clang++` 22+, `ld64.lld` and Python 3.11, configure still succeeds and skips
the Mach-O libc++ (`-DNIGHTCAP_BUILD_LIBCXX=OFF` does the same).

To supply the sources yourself, set `NIGHTCAP_APPLE_OSS=<dir>` (one folder per
Apple tag: `xnu-12377.121.6`, `Libc-1752.120.2`, `libpthread-539.100.4`,
`Libinfo-600`, `dyld-1378`, `libplatform-375.120.2`, `libmalloc-812.100.31`)
and `-DNIGHTCAP_LLVM_SOURCE_DIR=<dir>` (the unpacked llvm-project 23.1.4).

## Packages

All recipes build a Release tree with `-DCMAKE_INSTALL_PREFIX=/usr`. Build them
in a scratch folder and don't install them over your own setup.

| Package | Command |
|---|---|
| AppImage | `make appimage` |
| Arch | `make arch` or `makepkg` in `packaging/arch/` |
| DEB (Ubuntu 26.04) | `make deb` |
| RPM (Fedora 44, 45) | `make rpm`, or `make rpm FEDORA=45` for one release |
| Flatpak | `make flatpak-build` (installs beside the 0.x Flatpak) |
| Nix | `nix build` (untested) |

The Arch, Flatpak and Nix recipes pin LLVM and the Apple tags by checksum, so
they build offline.

`make deb` and `make rpm` build inside a container (podman, or docker) from
the distro's own packages and write each package with a `.sha256` beside it.
They fetch LLVM and the Apple sources by tag on the first run, into
`~/.cache/nightcap-packages`, and stop if configure would leave out any part
of Nightcap.

## Releasing

1. Bump the version in `CMakeLists.txt` and `packaging/arch/PKGBUILD`.
2. Write the `## X.Y.Z - YYYY-MM-DD` section in `CHANGELOG.md`.
3. Put a `<release version="X.Y.Z" date="YYYY-MM-DD">` entry first in
   `<releases>` of `packaging/desktop/io.github.CoderDayton.nightcap-mac.metainfo.xml`.
   Its date must match the CHANGELOG date.
4. `make release VERSION=X.Y.Z` builds every package into `dist/release/X.Y.Z`
   and checks them. `OUT=DIR` and `ONLY=deb,flatpak` narrow it.
5. `make release VERSION=X.Y.Z PUBLISH=1` tags `vX.Y.Z`, uploads the assets to a
   GitHub release and pushes `nightcap-mac-bin` and `nightcap-mac-git` to the AUR.
   Commit the AUR files it updates in `packaging/aur/`.

It needs `quick-sharun` (Arch host), `flatpak-builder`, `makepkg`, podman or
docker, and for publishing `gh auth login` and the AUR key
`~/.ssh/nightcap_aur_ed25519`. Publishing needs a clean `main` that matches
`origin/main`.

The Flatpak repo lives on this repo's Pages site,
`https://coderdayton.github.io/nightcap-mac/`, from the `gh-pages` branch. A
publish builds the signed OSTree repo, replaces `gh-pages` with one orphan
commit holding it, the `.flatpakref` and `.flatpakrepo` files, the public key and
the icon, and creates the Pages site if it doesn't exist. Pages is served from
that branch, which needs Actions turned on for the repo.

The Flatpak repo is signed with GPG key
`E9E8B4569F5AED3F2C3C1EDA0CBE52904180072E` ("Nightcap Mac Flatpak Signing"),
which must be in your keyring; `NIGHTCAP_FLATPAK_GPG_KEY` picks another. The
public key is committed at `packaging/flatpak/nightcap-mac-flatpak.gpg`. Back up
the secret key with `gpg --export-secret-keys E9E8B4569F5AED3F2C3C1EDA0CBE52904180072E > nightcap-mac-flatpak.key`
and keep that file private. If the key is lost, users have to re-add the remote.
