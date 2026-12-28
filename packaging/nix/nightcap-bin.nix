# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

# The published release AppImage, wrapped for Nix: installs without compiling and without a binary cache.
{
  lib,
  appimageTools,
  fetchurl,
  runCommand,
}:

let
  release = lib.importJSON ./release.json;
  pname = "nightcap-mac";
  inherit (release) version;
  src = fetchurl {
    url = "https://github.com/CoderDayton/nightcap-mac/releases/download/v${version}/Nightcap-Mac-x86_64.AppImage";
    sha256 = release.appimageSha256;
  };
  # appimageTools only unpacks SquashFS; this AppImage is DwarFS, which its static runtime unpacks itself.
  contents = runCommand "${pname}-${version}-extracted" { } ''
    install -m755 ${src} app.AppImage
    ./app.AppImage --appimage-extract >/dev/null
    mv AppDir $out
  '';
  appId = "io.github.CoderDayton.nightcap-mac";
in
appimageTools.wrapAppImage {
  inherit pname version;
  src = contents;

  # The AppImage runs the program named by its first argument.
  extraInstallCommands = ''
    mv $out/bin/${pname} $out/bin/nightcap
    printf '#!/bin/sh\nexec %s nightcap-updater "$@"\n' "$out/bin/nightcap" > $out/bin/nightcap-updater
    chmod +x $out/bin/nightcap-updater

    install -Dm644 ${contents}/${appId}.desktop -t $out/share/applications
    sed -i '/^X-AppImage-/d' $out/share/applications/${appId}.desktop
    (cd ${contents}/share && find icons -name '${appId}.*' -exec install -Dm644 {} $out/share/{} \;)
    # release.json can still name an AppImage from before Studio.
    if [ -e ${contents}/share/applications/${appId}-studio.desktop ]; then
      install -Dm644 ${contents}/share/applications/${appId}-studio.desktop -t $out/share/applications
      install -Dm644 ${contents}/${appId}-studio.svg -t $out/share/icons/hicolor/scalable/apps
    fi
    if [ -e ${contents}/share/mime/packages/${appId}-studio.xml ]; then
      install -Dm644 ${contents}/share/mime/packages/${appId}-studio.xml -t $out/share/mime/packages
    fi
  '';

  meta = {
    description = "Runs Roblox's macOS client on Linux (release AppImage)";
    homepage = "https://github.com/CoderDayton/nightcap-mac";
    license = lib.licenses.gpl3Plus;
    platforms = [ "x86_64-linux" ];
    sourceProvenance = [ lib.sourceTypes.binaryNativeCode ];
    mainProgram = "nightcap";
  };
}
