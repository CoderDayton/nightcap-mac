#!/usr/bin/env bash
# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Installs Nightcap Mac the way that fits this Linux:
#   curl -fsSL https://github.com/CoderDayton/nightcap-mac/releases/latest/download/install.sh | bash
# Options go after `bash -s --`. Run it again to update.
set -euo pipefail

repo=CoderDayton/nightcap-mac
app_id=io.github.CoderDayton.nightcap-mac
flatpakref=https://coderdayton.github.io/nightcap-mac/nightcap-mac.flatpakref
releases=${NIGHTCAP_INSTALL_RELEASES:-https://github.com/$repo/releases}
os_release=${NIGHTCAP_INSTALL_OS_RELEASE:-/etc/os-release}
appimage=${NIGHTCAP_INSTALL_APPIMAGE:-$HOME/Applications/Nightcap-Mac.AppImage}
link=$HOME/.local/bin/nightcap-mac
# Signs each release's SHA256SUMS; packaging/release/nightcap-mac-release.pub.
release_key='-----BEGIN PUBLIC KEY-----
MCowBQYDK2VwAyEAQrq2ORQWgIjUFE2AxpQYC5dwkWgBVNrUEOo/vzQNraU=
-----END PUBLIC KEY-----'

usage() {
  cat <<EOF
usage: install.sh [--method NAME] [--version X.Y.Z] [--yes] [--dry-run]
       install.sh --uninstall [--purge] [--yes]

  --method NAME   skip the question: appimage, flatpak, aur-bin, aur-git, deb, rpm or nix
  --version X.Y.Z install this release instead of the newest
  --yes           take the recommended answer to every question
  --dry-run       print what would run, change nothing
  --uninstall     remove Nightcap; your settings and Roblox stay unless you add --purge
EOF
}

say() { printf '%s\n' "$*"; }
fail() {
  printf 'nightcap install: %s\n' "$*" >&2
  exit 1
}

# Piped through bash, stdin is this script: questions and the commands we run read the terminal.
tty=/dev/null
if [[ -r /dev/tty ]] && { : </dev/tty; } 2>/dev/null; then tty=/dev/tty; fi

run() {
  printf '+ %s\n' "$*"
  ((dry)) || "$@" <"$tty"
}

as_root() {
  if ((EUID == 0)); then run "$@"; else run sudo "$@"; fi
}

# ask QUESTION DEFAULT(y|n): yes or no, with the default on Enter, --yes or no terminal.
ask() {
  local answer=
  if ((yes == 0)) && [[ $tty != /dev/null ]]; then
    printf '%s [%s] ' "$1" "$([[ $2 == y ]] && echo Y/n || echo y/N)" >/dev/tty
    read -r answer </dev/tty || true
  fi
  answer=${answer:-$2}
  [[ ${answer,,} == y* ]]
}

# choose: picks from the numbered `choices`, the first one being the recommended.
choose() {
  local i pick=
  say "How should Nightcap be installed?"
  for i in "${!choices[@]}"; do
    printf '  %d) %s%s\n' $((i + 1)) "$(describe "${choices[i]}")" "$( ((i == 0)) && echo ' (recommended)')"
  done
  if ((yes == 0)) && [[ $tty != /dev/null ]]; then
    printf 'Choose [1]: ' >/dev/tty
    read -r pick </dev/tty || true
  fi
  pick=${pick:-1}
  if ! [[ $pick =~ ^[0-9]+$ ]] || ((pick < 1 || pick > ${#choices[@]})); then fail "no choice $pick"; fi
  method=${choices[pick - 1]}
}

describe() {
  case $1 in
    aur-bin) echo "AUR nightcap-mac-bin: the release build, updated with your AUR helper" ;;
    aur-git) echo "AUR nightcap-mac-git: built here from the newest source" ;;
    deb) echo "Ubuntu package: apt installs it, Nightcap updates it from Settings" ;;
    rpm) echo "Fedora package: dnf installs it, Nightcap updates it from Settings" ;;
    nix) echo "Nix: nix profile install from the release's flake" ;;
    flatpak) echo "Flatpak: sandboxed, updated by flatpak update" ;;
    appimage) echo "AppImage in ~/Applications: one file, updates itself" ;;
  esac
}

read_os() {
  ID='' ID_LIKE='' VERSION_ID='' UBUNTU_CODENAME='' PRETTY_NAME=''
  # shellcheck disable=SC1090
  [[ -r $os_release ]] && . "$os_release"
  family=" $ID $ID_LIKE "
}

# The ways that fit this system, best first.
detect() {
  choices=()
  # SteamOS and Fedora Atomic keep /usr read-only.
  local immutable=0
  [[ $ID == steamos || -e ${NIGHTCAP_INSTALL_OSTREE:-/run/ostree-booted} ]] && immutable=1
  if [[ $ID == nixos ]]; then
    choices+=(nix)
  elif ((immutable)); then
    :
  elif [[ $family == *" arch "* ]]; then
    choices+=(aur-bin aur-git)
  elif [[ $family == *" fedora "* && $VERSION_ID =~ ^(44|45)$ ]]; then
    choices+=(rpm)
  elif [[ ($ID == ubuntu && ${VERSION_ID%%.*} -ge 26) || $UBUNTU_CODENAME == resolute ]]; then
    choices+=(deb)
  fi
  command -v flatpak >/dev/null && choices+=(flatpak)
  [[ $ID == nixos ]] || choices+=(appimage)
  [[ $ID != nixos ]] && command -v nix >/dev/null && choices+=(nix)
  return 0
}

latest_version() {
  local url
  url=$(curl -fsSLI -o /dev/null -w '%{url_effective}' "$releases/latest") || fail "cannot reach GitHub"
  [[ $url =~ /tag/v([0-9]+\.[0-9]+\.[0-9]+)$ ]] || fail "no published release at $releases"
  printf '%s' "${BASH_REMATCH[1]}"
}

# fetch ASSET: downloads it into $work and checks it against the signed SHA256SUMS.
fetch() {
  local base=$releases/download/v$version
  if [[ ! -f $work/SHA256SUMS ]]; then
    command -v openssl >/dev/null || fail "openssl is needed to check the download's signature"
    curl -fsSL "$base/SHA256SUMS" -o "$work/SHA256SUMS" || fail "v$version has no SHA256SUMS"
    curl -fsSL "$base/SHA256SUMS.sig" -o "$work/SHA256SUMS.sig" || fail "v$version has no SHA256SUMS.sig"
    printf '%s\n' "${NIGHTCAP_INSTALL_PUBLIC_KEY:-$release_key}" >"$work/release.pub"
    openssl pkeyutl -verify -pubin -inkey "$work/release.pub" -rawin -in "$work/SHA256SUMS" \
      -sigfile "$work/SHA256SUMS.sig" >/dev/null 2>&1 ||
      fail "SHA256SUMS for v$version is not signed by the Nightcap release key; nothing was installed"
  fi
  local want
  want=$(awk -v n="$1" '$2 == n || $2 == "*" n { print $1; exit }' "$work/SHA256SUMS")
  [[ -n $want ]] || fail "$1 is not in v$version's SHA256SUMS"
  say "Downloading $1"
  curl -fL --progress-bar "$base/$1" -o "$work/$1" || fail "cannot download $1"
  [[ $(sha256sum "$work/$1" | cut -d' ' -f1) == "$want" ]] || fail "$1 does not match SHA256SUMS"
}

aur() {
  local package=$1 helper
  for helper in paru yay; do
    if command -v $helper >/dev/null; then
      run $helper -S --needed "$package"
      return
    fi
  done
  if ! command -v makepkg >/dev/null || ! command -v git >/dev/null; then fail "the AUR needs git and base-devel"; fi
  run git clone --depth 1 "https://aur.archlinux.org/$package.git" "$work/$package"
  run env -C "$work/$package" makepkg -si --needed
}

install_method() {
  case $method in
    appimage)
      fetch Nightcap-Mac-x86_64.AppImage
      run mkdir -p "${appimage%/*}" "${link%/*}"
      run install -m 0755 "$work/Nightcap-Mac-x86_64.AppImage" "$appimage"
      run ln -sfn "$appimage" "$link"
      nightcap=$appimage
      ;;
    flatpak)
      run flatpak install --user --noninteractive --or-update --from "$flatpakref"
      nightcap=
      ;;
    aur-bin | aur-git) aur "nightcap-mac-${method#aur-}" ;;
    deb)
      fetch "nightcap-mac_${version}-1_amd64.deb"
      as_root apt-get install -y "$work/nightcap-mac_${version}-1_amd64.deb"
      ;;
    rpm)
      fetch "nightcap-mac-$version-1.fc$VERSION_ID.x86_64.rpm"
      as_root dnf install -y "$work/nightcap-mac-$version-1.fc$VERSION_ID.x86_64.rpm"
      ;;
    nix)
      # main's default package is the newest release's AppImage; an older tag only has the source build.
      if [[ $version == "$(latest_version)" ]]; then
        run nix --extra-experimental-features 'nix-command flakes' profile install "github:$repo"
      else
        command -v cachix >/dev/null && run cachix use nightcap-mac
        run nix --extra-experimental-features 'nix-command flakes' profile install "github:$repo/v$version"
      fi
      nightcap=$HOME/.nix-profile/bin/nightcap
      ;;
    *) fail "unknown method '$method' (see --help)" ;;
  esac
}

# The app menu entry and Roblox links, through Nightcap's own code (Settings > System does the same).
set_up_desktop() {
  local flags=()
  [[ $method == appimage ]] && ask "Add Nightcap to your app menu?" y && flags+=(--add-to-app-menu)
  if ask "Open Roblox's Play buttons on the website with Nightcap?" y; then
    if [[ $method == flatpak ]]; then
      command -v xdg-mime >/dev/null || {
        say "Pick Nightcap for Roblox links in your desktop's default apps settings."
        return
      }
      run xdg-mime default "$app_id.desktop" x-scheme-handler/roblox-player x-scheme-handler/roblox
      return
    fi
    flags+=(--open-roblox-links)
  fi
  ((${#flags[@]})) || return 0
  run "$nightcap" "${flags[@]}" ||
    say "That didn't take; Settings > System > Desktop has the same switches."
}

uninstall() {
  local found=0
  if [[ -e $appimage || -L $link ]]; then
    found=1
    run rm -f "$appimage" "$link" "$data/applications/$app_id.appimage.desktop" \
      "$data/applications/$app_id-studio.appimage.desktop" "$data/mime/packages/$app_id-studio.appimage.xml"
  fi
  if command -v flatpak >/dev/null && flatpak info --user "$app_id" >/dev/null 2>&1; then
    found=1
    run flatpak uninstall --user --noninteractive "$app_id"
  fi
  local package
  for package in nightcap-mac nightcap-mac-bin nightcap-mac-git; do
    if command -v pacman >/dev/null && pacman -Qq "$package" >/dev/null 2>&1; then
      found=1
      as_root pacman -R --noconfirm "$package"
    fi
  done
  if command -v dpkg-query >/dev/null && dpkg-query -W nightcap-mac >/dev/null 2>&1; then
    found=1
    as_root apt-get remove -y nightcap-mac
  elif command -v rpm >/dev/null && rpm -q nightcap-mac >/dev/null 2>&1; then
    found=1
    as_root dnf remove -y nightcap-mac
  fi
  if command -v nix >/dev/null &&
    grep -q "$repo" < <(nix --extra-experimental-features nix-command profile list 2>/dev/null); then
    found=1
    run nix --extra-experimental-features 'nix-command flakes' profile remove nightcap-mac
  fi
  ((found)) || say "No Nightcap Mac install found."
  if ((purge)) && ask "Delete Nightcap's settings, logs and the Roblox it downloaded?" y; then
    run rm -rf "$config/nightcap" "$data/nightcap" "$state/nightcap" "$cache/nightcap" "$HOME/.var/app/$app_id"
    say "Your Roblox sign-in stays in the desktop keyring until you sign out or remove it there."
  fi
}

main() {
  method='' version='' yes=0 dry=0 action=install purge=0
  while (($#)); do
    case $1 in
      --method) method=${2:-} && shift ;;
      --version) version=${2:-} && shift ;;
      --yes | -y) yes=1 ;;
      --dry-run) dry=1 ;;
      --uninstall) action=uninstall ;;
      --purge) purge=1 ;;
      -h | --help) usage && return 0 ;;
      *) usage >&2 && fail "unknown option $1" ;;
    esac
    shift
  done
  [[ $(uname -m) == x86_64 ]] || fail "Nightcap Mac runs on x86_64 only"
  config=${XDG_CONFIG_HOME:-$HOME/.config} data=${XDG_DATA_HOME:-$HOME/.local/share}
  state=${XDG_STATE_HOME:-$HOME/.local/state} cache=${XDG_CACHE_HOME:-$HOME/.cache}
  if [[ $action == uninstall ]]; then
    uninstall
    return
  fi

  command -v curl >/dev/null || fail "curl is needed"
  read_os
  detect
  if [[ -n $method ]]; then
    [[ " ${choices[*]} " == *" $method "* ]] || fail "$method does not fit ${PRETTY_NAME:-this system} (fits: ${choices[*]})"
  fi
  [[ -n $version ]] || version=$(latest_version)
  [[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || fail "version '$version' is not X.Y.Z"
  say "Nightcap Mac $version for ${PRETTY_NAME:-Linux}"
  [[ -n $method ]] || choose

  work=$(mktemp -d)
  trap 'rm -rf "$work"' EXIT
  nightcap=nightcap
  install_method
  set_up_desktop
  say "Nightcap Mac $version is installed. Start it from your app menu$([[ $method == appimage ]] && echo ", or run nightcap-mac")."
}

main "$@"
