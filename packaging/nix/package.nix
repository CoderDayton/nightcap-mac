{
  lib,
  stdenv,
  fetchurl,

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
  src = ../..;

  lines = lib.splitString "\n" (builtins.readFile (lib.path.append src "CMakeLists.txt"));
  matches = map (builtins.match "[[:space:]]*VERSION[[:space:]]+([0-9][0-9.]*).*") lines;
  match = lib.findFirst (m: m != null) null matches;
  version =
    if match == null then throw "could not find VERSION in CMakeLists.txt" else builtins.elemAt match 0;

  llvmSource = fetchurl {
    url = "https://github.com/llvm/llvm-project/releases/download/llvmorg-23.1.4/llvm-project-23.1.4.src.tar.xz";
    sha256 = "819ecf7351f1a66f76b2d701d8942faaf5faeb324cb90c9d5b090de142434bb2";
  };
  appleSource =
    repo: tag: sha256:
    {
      inherit tag;
      archive = fetchurl {
        url = "https://github.com/apple-oss-distributions/${repo}/archive/refs/tags/${tag}.tar.gz";
        inherit sha256;
      };
    };
  appleSources = [
    (appleSource "xnu" "xnu-12377.121.6" "3898466e5f4ba16c6e2ea291987e097792349a0b34dda89191c4b5e8da29118c")
    (appleSource "Libc" "Libc-1752.120.2" "b7b6c6d185ef59187c392824ef464a0ebdb6b962d1574abbb93d3aa15e20d826")
    (appleSource "libpthread" "libpthread-539.100.4" "c815492b81044b1cf8d53b124a9ac9503697439e96325daac982adad934d7cd4")
    (appleSource "Libinfo" "Libinfo-600" "ea37be1f7876e8ca20761ab03f484f1cb0fa1ac15c437bb5615167c88529563b")
    (appleSource "dyld" "dyld-1378" "509c8b081153a7b9ff08d6ddf0a681c0ab5190e1e336ef2e9748b801bdb9c59e")
    (appleSource "libplatform" "libplatform-375.120.2" "c0962595da8899cf54445698fd71bddc2118edb8ce8e3d6e11a29ef96ad754bc")
    (appleSource "libmalloc" "libmalloc-812.100.31" "a2966b7790c9dc7b66af22160070b9f7faa9aceb8eb1f89b36cbeb82811d5fff")
  ];
in
stdenv.mkDerivation (finalAttrs: {
  pname = "nightcap";
  inherit version src;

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
    sdl3
    sdl3-ttf
    spirv-headers
    vulkan-headers
    vulkan-loader
    vulkan-memory-allocator
    webkitgtk_6_0
    zlib
  ];

  preConfigure = ''
    export NIGHTCAP_APPLE_OSS="$NIX_BUILD_TOP/apple-oss"
    mkdir -p "$NIX_BUILD_TOP/llvm-src"
    tar -xf ${llvmSource} -C "$NIX_BUILD_TOP/llvm-src" --strip-components=1
    ${lib.concatMapStrings (source: ''
      mkdir -p "$NIGHTCAP_APPLE_OSS/${source.tag}"
      tar -xzf ${source.archive} -C "$NIGHTCAP_APPLE_OSS/${source.tag}" --strip-components=1
    '') appleSources}
    cmakeFlagsArray+=("-DNIGHTCAP_LLVM_SOURCE_DIR=$NIX_BUILD_TOP/llvm-src")
  '';

  cmakeFlags = [
    "-DCMAKE_BUILD_TYPE=Release"
    "-DCMAKE_INSTALL_LIBDIR=lib"
    "-DBUILD_TESTING=OFF"
    "-DNIGHTCAP_SDL=ON"
    "-DNIGHTCAP_CURL=ON"
    "-DNIGHTCAP_UI=ON"
    "-DNIGHTCAP_WEBVIEW=ON"
  ];

  postInstall = ''
    for binary in $out/bin/*; do
      wrapProgram "$binary" --prefix LD_LIBRARY_PATH : ${lib.makeLibraryPath finalAttrs.buildInputs} --prefix GIO_EXTRA_MODULES : "${glib-networking}/lib/gio/modules"
    done
    install -Dm644 ${finalAttrs.src}/LICENSE "$out/share/licenses/${finalAttrs.pname}/LICENSE"
  '';

  meta = with lib; {
    description = "Runs Roblox's macOS client on Linux";
    homepage = "https://github.com/CoderDayton/nightcap";
    license = licenses.asl20;
    platforms = [ "x86_64-linux" ];
    mainProgram = "nightcap";
  };
})
