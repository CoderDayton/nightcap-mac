# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later
{
  lib,
  stdenv,
  callPackage,

  cmake,
  git,
  ninja,
  pkg-config,
  python3,
  makeWrapper,
  llvmPackages_22,

  curl,
  elfutils,
  ffmpeg,
  fontconfig,
  gamemode,
  glib-networking,
  gtk4,
  kdePackages,
  libglvnd,
  libpng,
  libsecret,
  libyaml,
  minizip,
  nlohmann_json,
  openssl,
  openxr-loader,
  sdl3,
  sdl3-ttf,
  spirv-headers,
  vulkan-headers,
  vulkan-loader,
  vulkan-memory-allocator,
  webkitgtk_6_0,
  zlib,
}:
let
  sources = callPackage ./sources.nix { };

  declared = lib.concatMap (
    line:
    let
      number = builtins.match "[[:space:]]*VERSION[[:space:]]+([0-9][0-9.]*).*" line;
    in
    lib.optionals (number != null) number
  ) (lib.splitString "\n" (builtins.readFile ../../CMakeLists.txt));

  unpackApple = source: ''
    mkdir -p "$NIGHTCAP_APPLE_OSS/${source.tag}"
    tar -xzf ${source.archive} -C "$NIGHTCAP_APPLE_OSS/${source.tag}" --strip-components=1
  '';
in
stdenv.mkDerivation (finalAttrs: {
  pname = "nightcap";
  version =
    if declared == [ ] then throw "could not find VERSION in CMakeLists.txt" else builtins.head declared;
  src = ../..;

  nativeBuildInputs = [
    cmake
    git
    ninja
    pkg-config
    python3
    makeWrapper
    llvmPackages_22.clang-unwrapped
    llvmPackages_22.lld
  ];

  buildInputs = [
    curl
    elfutils
    ffmpeg
    fontconfig
    gamemode
    glib-networking
    gtk4
    kdePackages.qtbase
    kdePackages.qtdeclarative
    kdePackages.qtsvg
    kdePackages.kirigami
    libglvnd
    libpng
    libsecret
    libyaml
    llvmPackages_22.libllvm
    minizip
    nlohmann_json
    openssl
    openxr-loader
    sdl3
    sdl3-ttf
    spirv-headers
    vulkan-headers
    vulkan-loader
    vulkan-memory-allocator
    webkitgtk_6_0
    zlib
  ];

  cmakeFlags = [
    (lib.cmakeFeature "CMAKE_BUILD_TYPE" "Release")
    (lib.cmakeFeature "CMAKE_INSTALL_LIBDIR" "lib")
    (lib.cmakeBool "BUILD_TESTING" false)
    (lib.cmakeBool "NIGHTCAP_SDL" true)
    (lib.cmakeBool "NIGHTCAP_CURL" true)
    (lib.cmakeBool "NIGHTCAP_UI" true)
    (lib.cmakeBool "NIGHTCAP_WEBVIEW" true)
  ];

  preConfigure = ''
    export NIGHTCAP_APPLE_OSS="$NIX_BUILD_TOP/apple-oss"
    mkdir -p "$NIX_BUILD_TOP/llvm-src"
    tar -xf ${sources.llvm} -C "$NIX_BUILD_TOP/llvm-src" --strip-components=1
    ${lib.concatMapStrings unpackApple sources.apple}
    cmakeFlagsArray+=("-DNIGHTCAP_LLVM_SOURCE_DIR=$NIX_BUILD_TOP/llvm-src")
  '';

  postInstall = ''
    for program in "$out"/bin/*; do
      wrapProgram "$program" \
        --prefix LD_LIBRARY_PATH : ${lib.makeLibraryPath finalAttrs.buildInputs} \
        --prefix GIO_EXTRA_MODULES : "${glib-networking}/lib/gio/modules"
    done
    install -Dm644 ${finalAttrs.src}/LICENSE "$out/share/licenses/${finalAttrs.pname}/LICENSE"
  '';

  meta = {
    description = "Runs Roblox's macOS client on Linux";
    homepage = "https://github.com/CoderDayton/nightcap-mac";
    license = lib.licenses.gpl3Plus;
    platforms = [ "x86_64-linux" ];
    mainProgram = "nightcap";
  };
})
