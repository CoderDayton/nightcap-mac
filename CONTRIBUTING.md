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
  (without it the sign-in stays in a private file), KWindowSystem (without it
  the launcher can't ask KWin to blur the desktop behind it), GameMode

<details>
<summary>Arch Linux</summary>

```sh
sudo pacman -S --needed base-devel cmake ninja git pkgconf clang lld llvm \
  llvm-libs python nlohmann-json spirv-headers vulkan-headers \
  vulkan-icd-loader sdl3 sdl3_ttf curl openssl \
  libyaml libpng libelf minizip fontconfig gtk4 webkitgtk-6.0 \
  qt6-declarative qt6-shadertools qt6-svg kirigami kwindowsystem \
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
| `src/settings`, `src/ui` | the Settings backend, and the Kirigami launcher (`nightcap_launcher`: Home, Servers, Settings) that also shows the failure, sign-in and update dialogs |
| `include/nightcap/<module>/`, `tests/`, `tools/` | public headers, GoogleTest tests, dev tools |

## Dev tools

| Tool | Use |
|---|---|
| `nightcap-loader-probe [--list] <exe>` | loads a client build without running it and lists the imports Nightcap doesn't bind yet |
| `nightcap-macho-inspect` | prints what the Mach-O parser sees (`--summary`, `--dylibs`, `--rebases`, `--binds`, `--exports`) |
| `nightcap --headless` | runs without SDL |
| `tools/re/vr-offsets [--json] [RobloxPlayer ...]` | finds the VR vtable slots and fields of each client build (all payloads by default) and compares them with what the VR patch assumes; exits 1 on a difference |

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
- `vr_xr_test` needs a running OpenXR runtime and `NIGHTCAP_TEST_XR=1`.
  Monado's null compositor works. Its IPC socket must fit in 108 bytes, so
  give it a short `XDG_RUNTIME_DIR`, and give it a stdin it can poll:

  ```sh
  export XDG_RUNTIME_DIR=/tmp/xr-test XRT_COMPOSITOR_NULL=1
  sleep 60 | monado-service &
  NIGHTCAP_TEST_XR=1 XR_RUNTIME_JSON=/usr/share/openxr/1/openxr_monado.json build/tests/vr_xr_test
  ```

## Performance tools

These live in `tools/perf/`, run from the source tree, and are not installed or
packaged. Point the XDG variables at a throwaway folder first, as above.

**Heap counter** preloads a malloc wrapper into any process and counts calls,
bytes allocated and freed, live bytes and the peak. It writes a
`[heap] pid <pid>` line every `NIGHTCAP_HEAP_COUNTER_INTERVAL_MS` (default
10000, 0 for none) to `NIGHTCAP_HEAP_COUNTER_FILE`, or stderr when unset, and a
`total` line at exit. Child processes inherit the preload and report under
their own pid. `ninja nightcap_heap_counter` builds it.

```sh
NIGHTCAP_HEAP_COUNTER_FILE=/tmp/heap.log \
  LD_PRELOAD=build/tools/perf/heap-counter/libnightcap_heap_counter.so \
  build/tools/run/nightcap
```

**Startup benchmark** runs a command several times with
`NIGHTCAP_AUTO_EXIT_AFTER_PRESENT_MS` set and prints a Markdown table: seconds
to the first present, total run time, exit code, peak `rss_mib` from the
`[perf]` lines and fps from the `[frames]` lines, with the median, min and max.
A run that times out, exits non-zero or never presents is marked failed. An
`@env` argument becomes `env NIGHTCAP_AUTO_EXIT_AFTER_PRESENT_MS=<ms>`, for
wrappers that reset the environment. `--json FILE` and `--log-dir DIR` keep the
data and the raw logs.

```sh
tools/perf/startup-bench --runs 5 --json /tmp/startup.json -- build/tools/run/nightcap
```

**Build comparison** runs the startup benchmark on two builds, alternating
A, B, A, B, and prints the median of each metric with the difference. Each side
is a git ref, `worktree` for the current tree, or the path to a built
`nightcap`. Refs are exported with their submodules and built (only the
`nightcap` target) under `$XDG_CACHE_HOME/nightcap/bench-compare/`, and the
export is removed unless you pass `--keep`; the builds stay and are reused for
the same commit.
`--dry-run` prints the git and cmake commands without running them, and
`--wrap` runs each build's `nightcap` through a wrapper command.

```sh
tools/perf/bench-compare --runs 5 main worktree
```

**Upscaler benchmark** runs SGSR 2, FSR 3.1 and TAA on a fixed synthetic frame
(noise over a gradient, depth in blocks, a camera moving along x) and prints the
GPU time of each step: depth, each upscaler pass, and the SA-RCAS sharpen. The
default is the upscalers at 50, 67 and 80% of 3440x1360, 300 frames each after
30 to warm up, with the median, mean and 90th percentile; TAA runs only at
`--scale 100`, which also times FSR 3.1 and SGSR 2 anti-aliasing at full size.
It needs the GPU and a display for SDL. `--upscaler sgsr2,fsr3,taa`,
`--scale 50,67,100`, `--display WxH`, `--frames`, `--sharpness`, `--still` and
`--json FILE` change the run. `--quality` scores the image instead: a
CPU-drawn scene (thin wires, poles, a checkerboard and fine stripes at three
depths) against an 8x8-supersampled reference, as PSNR still, while panning
and while panning fast, plus flicker (luma's standard deviation on a still
scene) and shimmer (how far frame-to-frame change strays from the
reference's), with a no-anti-aliasing row at 100%. It scores the image
unsharpened unless `--sharpness` is given. `--walker` scores a jittered,
animated character instead, as the error on the body and beside it while it
stands, walks, idles, is followed by the camera and is passed by it. The opaque image
differs from colour in one block in ten; `--no-opaque` leaves it out, as when
nothing see-through is drawn. Compare builds on
the same GPU clocks: the synthetic frame gives steady relative numbers, and the
game's own frames cost somewhat more; [Performance](docs/PERFORMANCE.md) has
in-game numbers. `ninja nightcap-upscale-bench` builds it.

```sh
build/tools/perf/upscale-bench/upscale-bench --scale 67 --json /tmp/upscale.json
build/tools/perf/upscale-bench/upscale-bench --quality --scale 100 --display 1280x720
```

`ctest --test-dir build -R perf_` runs the tests for all three, using a fake
`nightcap`.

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

Without a system VulkanMemoryAllocator (Arch has it only in the AUR), configure
downloads its 3.5.0 tag by checksum into the build tree;
`-DNIGHTCAP_VMA_SOURCE_DIR=<dir>` points at an unpacked copy instead.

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
| Nix | `nix build .#nightcap-mac-src` |

The Arch, Flatpak and Nix recipes pin LLVM and the Apple tags by checksum, so
they build offline.

`make deb` and `make rpm` build inside a container (podman, or docker) from
the distro's own packages.
They fetch LLVM and the Apple sources by tag on the first run, into
`~/.cache/nightcap-packages`, and stop if configure would leave out any part
of Nightcap.

Release builds compile through ccache: `release.sh` sets the CMake compiler
launcher when `ccache` is installed, the DEB and RPM containers keep one cache
per distro in `~/.cache/nightcap-packages/ccache-<distro>`, and the Flatpak
uses `flatpak-builder --ccache`. `NIGHTCAP_CCACHE=0` turns all of it off.

## Releasing

1. Finish the `## X.Y.Z - YYYY-MM-DD` section in `CHANGELOG.md`. Pull requests add
   their entries under `## X.Y.Z - unreleased`; replace `unreleased` with the date.
2. Run `make bump VERSION=X.Y.Z SUMMARY="..."`. It sets the version in
   `CMakeLists.txt` and `packaging/arch/PKGBUILD` and puts a `<release>` entry dated
   today, with `SUMMARY` as its note, first in
   `packaging/desktop/io.github.CoderDayton.nightcap-mac.metainfo.xml.in`. The dates
   must match; `packaging/release/bump-version.sh --date YYYY-MM-DD` sets another.
3. Merge the change into `main`, then run the **Release** workflow from the Actions
   tab with the version. Leave **publish** off for a dry run.

The workflow checks the version, changelog and tag, then builds the AppImage,
Arch package, DEB, RPMs, Flatpak and the Nix flake in parallel. The Nix build
must report the release version and commit; on a publishing run it is pushed
to the `nightcap-mac` Cachix cache for the flake's source package. The
default package wraps the release AppImage, named with its checksum in
`packaging/nix/release.json`. Publishing starts only after
every one of them has built: a draft GitHub release with all assets and
a signed `SHA256SUMS`, the Flatpak repo on Pages, the `vX.Y.Z` tag, the published
release, then `nightcap-mac-bin` and `nightcap-mac-git` on the AUR, and a commit
on `main` that points `packaging/nix/release.json` at the new AppImage. The AUR
is the only copy of the published AUR files; `packaging/aur/` holds the
templates. If a step fails, rerunning the workflow picks up after the last
finished one.

The workflow needs the repository secrets `FLATPAK_GPG_KEY`, the armored secret
signing key, and `CACHIX_AUTH_TOKEN`, a write token for the Cachix cache, and in
the `release` environment `AUR_SSH_PRIVATE_KEY`, the SSH
key registered on the AUR account that maintains the packages, and
`RELEASE_SIGNING_KEY`, the Ed25519 private key (PEM) that signs `SHA256SUMS`,
and `RELEASE_PUSH_KEY`, the private half of the repository's write deploy key,
which `main`'s ruleset lets push without a pull request.
Its public half is `packaging/release/nightcap-mac-release.pub`; every build
embeds it (`-DNIGHTCAP_RELEASE_KEY=` points elsewhere), and Nightcap installs
an update only when `SHA256SUMS.sig` verifies with it. `release.sh` refuses to
start without the public key and to publish without the private one.

`make release VERSION=X.Y.Z` runs the same script locally and builds every
package into `dist/release/X.Y.Z`; `OUT=DIR` and `ONLY=deb,rpm` narrow it, and
`PUBLISH=1` publishes. Locally it needs `makepkg`, podman or docker,
`flatpak-builder`, `packaging/appimage/fetch-tools.sh` for the AppImage tools,
and for publishing `gh auth login`, the AUR key `~/.ssh/nightcap_aur_ed25519`
and the signing key `~/.ssh/nightcap_release_ed25519.pem` (`NIGHTCAP_RELEASE_KEY`).
Publishing needs a clean checkout of a commit on `origin/main`.

The Flatpak repo lives on this repo's Pages site,
`https://coderdayton.github.io/nightcap-mac/`, from the `gh-pages` branch. A
publish builds the signed OSTree repo, replaces `gh-pages` with one orphan
commit holding it, the `.flatpakref` and `.flatpakrepo` files, the public key and
the icon, and creates the Pages site if it doesn't exist. Pages is served from
that branch.

The Flatpak repo is signed with GPG key
`E9E8B4569F5AED3F2C3C1EDA0CBE52904180072E` ("Nightcap Mac Flatpak Signing"),
which must be in your keyring; `NIGHTCAP_FLATPAK_GPG_KEY` picks another. The
public key is committed at `packaging/flatpak/nightcap-mac-flatpak.gpg`. Back up
the secret key with `gpg --export-secret-keys E9E8B4569F5AED3F2C3C1EDA0CBE52904180072E > nightcap-mac-flatpak.key`
and keep that file private. If the key is lost, users have to re-add the remote.
