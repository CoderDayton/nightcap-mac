#!/usr/bin/env bash
# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later
#
# packaging/install/install.sh against a signed release in a folder, on made-up systems.
set -uo pipefail

root=$(cd "$(dirname "$0")/../.." && pwd)
script=$root/packaging/install/install.sh
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
failures=0

check() {
  local name=$1
  shift
  if "$@"; then
    printf 'ok    %s\n' "$name"
  else
    printf 'FAIL  %s\n' "$name"
    failures=$((failures + 1))
  fi
}
has() { grep -qF -- "$2" "$1" || { printf '      %s lacks: %s\n' "$1" "$2"; sed 's/^/      | /' "$1"; false; }; }
lacks() { ! grep -qF -- "$2" "$1" || { printf '      %s has: %s\n' "$1" "$2"; false; }; }

# Only these programs exist, so this machine's own flatpak, nix or paru can't leak in.
bin=$work/bin
mkdir -p "$bin"
for tool in bash env uname curl openssl awk sha256sum cut mktemp rm mkdir install ln cat grep; do
  ln -s "$(command -v $tool)" "$bin/$tool"
done
printf '#!/bin/sh\nexec "$@"\n' >"$bin/sudo"
chmod +x "$bin/sudo"
stub() {
  mkdir -p "$1"
  printf '#!/bin/sh\necho "%s $*" >>"%s"\n' "$2" "$work/calls" >"$1/$2"
  chmod +x "$1/$2"
}

version=1.2.3
release=$work/release/download/v$version
mkdir -p "$release"
openssl genpkey -algorithm ed25519 -out "$work/key.pem" 2>/dev/null
openssl pkey -in "$work/key.pem" -pubout -out "$work/key.pub"
# shellcheck disable=SC2016 # expands in the stub, not here
printf '#!/bin/sh\necho "AppImage $APPIMAGE $*" >>"%s"\n' "$work/calls" >"$release/Nightcap-Mac-x86_64.AppImage"
for asset in "nightcap-mac_${version}-1_amd64.deb" "nightcap-mac-$version-1.fc45.x86_64.rpm"; do
  echo "$asset" >"$release/$asset"
done
sign() {
  (cd "$release" && sha256sum -- *.AppImage *.deb *.rpm >SHA256SUMS)
  openssl pkeyutl -sign -inkey "${1:-$work/key.pem}" -rawin -in "$release/SHA256SUMS" -out "$release/SHA256SUMS.sig"
}
sign

# run_on OS-RELEASE-LINES EXTRA-PATH ARGS...: output in $work/out, exit code in $status.
run_on() {
  printf '%b\n' "$1" >"$work/os-release"
  local extra=$2
  shift 2
  rm -rf "${work:?}/home" "$work/calls"
  mkdir -p "$work/home"
  # The installed AppImage reports APPIMAGE, as its runtime would.
  env -i HOME="$work/home" PATH="$extra:$bin" APPIMAGE="$work/home/Applications/Nightcap-Mac.AppImage" \
    NIGHTCAP_INSTALL_OS_RELEASE="$work/os-release" NIGHTCAP_INSTALL_RELEASES="file://$work/release" \
    NIGHTCAP_INSTALL_PUBLIC_KEY="$(cat "$work/key.pub")" NIGHTCAP_INSTALL_OSTREE="$work/no-ostree" \
    bash "$script" --version "$version" --yes "$@" >"$work/out" 2>&1 </dev/null
  status=$?
  touch "$work/calls"
}

run_on 'ID=cachyos\nID_LIKE=arch' "$work/arch" --dry-run
check "an Arch system without a helper needs makepkg" has "$work/out" "the AUR needs git and base-devel"
stub "$work/arch" paru
run_on 'ID=cachyos\nID_LIKE=arch' "$work/arch" --dry-run
check "Arch takes nightcap-mac-bin from the AUR" has "$work/out" "+ paru -S --needed nightcap-mac-bin"
check "then asks Nightcap to open Roblox links" has "$work/out" "+ nightcap --open-roblox-links"
run_on 'ID=cachyos\nID_LIKE=arch' "$work/arch" --dry-run --method aur-git
check "--method aur-git builds from source" has "$work/out" "+ paru -S --needed nightcap-mac-git"

run_on 'ID=fedora\nVERSION_ID=45' "" --dry-run
check "Fedora 45 installs the fc45 RPM it downloaded" has "$work/out" "nightcap-mac-$version-1.fc45.x86_64.rpm"
check "with dnf as root" has "$work/out" "+ sudo dnf install -y /"
run_on 'ID=ubuntu\nVERSION_ID="26.04"' "" --dry-run
check "Ubuntu 26.04 installs the DEB" has "$work/out" "+ sudo apt-get install -y /"
run_on 'ID=linuxmint\nID_LIKE="ubuntu debian"\nUBUNTU_CODENAME=noble' "" --dry-run
check "a 24.04-based Mint gets the AppImage" has "$work/out" "Nightcap-Mac.AppImage"
lacks_deb() { lacks "$work/out" "apt-get"; }
check "and not the DEB" lacks_deb
run_on 'ID=fedora\nVERSION_ID=45' "" --dry-run --method deb
check "--method that doesn't fit is refused" has "$work/out" "deb does not fit"

stub "$work/deck" flatpak
run_on 'ID=steamos\nID_LIKE=arch' "$work/deck" --dry-run
check "SteamOS gets the Flatpak, not the AUR" has "$work/out" "+ flatpak install --user --noninteractive --or-update --from"
check "and without xdg-mime points to the desktop's settings for links" has "$work/out" "Pick Nightcap for Roblox links"

stub "$work/deck" xdg-mime
run_on 'ID=steamos\nID_LIKE=arch' "$work/deck" --dry-run
check "the Flatpak takes Roblox links through xdg-mime" \
  has "$work/out" "+ xdg-mime default io.github.CoderDayton.nightcap-mac.desktop x-scheme-handler/roblox-player"

run_on 'ID=debian\nVERSION_ID=13' ""
check "Debian installs the AppImage" test "$status" -eq 0
check "into ~/Applications, runnable" test -x "$work/home/Applications/Nightcap-Mac.AppImage"
check "with nightcap-mac on PATH" test -L "$work/home/.local/bin/nightcap-mac"
check "and adds it to the menu and Roblox links in one call" \
  has "$work/calls" "AppImage $work/home/Applications/Nightcap-Mac.AppImage --add-to-app-menu --open-roblox-links"

openssl genpkey -algorithm ed25519 -out "$work/other.pem" 2>/dev/null
sign "$work/other.pem"
run_on 'ID=debian' ""
check "a release signed by another key installs nothing" test ! -e "$work/home/Applications/Nightcap-Mac.AppImage"
check "and says why" has "$work/out" "is not signed by the Nightcap release key"
sign
echo tampered >>"$release/Nightcap-Mac-x86_64.AppImage"
run_on 'ID=debian' ""
check "a download that doesn't match SHA256SUMS is refused" has "$work/out" "does not match SHA256SUMS"
check "and not installed" test ! -e "$work/home/Applications/Nightcap-Mac.AppImage"

mkdir -p "$work/home/Applications" "$work/home/.local/bin"
run_on 'ID=debian' "" --uninstall
check "uninstall without an install says so" has "$work/out" "No Nightcap Mac install found"

embedded=$(awk '/BEGIN PUBLIC KEY/,/END PUBLIC KEY/' "$script" | sed "s/^release_key='//; s/'$//")
check "the script trusts packaging/release/nightcap-mac-release.pub" \
  test "$embedded" = "$(cat "$root/packaging/release/nightcap-mac-release.pub")"

((failures == 0)) || { echo "$failures failed"; exit 1; }
