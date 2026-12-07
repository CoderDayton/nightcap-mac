# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later
# shellcheck shell=bash disable=SC2034 # Sourced: the scripts that source it read these.

readonly app_id=io.github.CoderDayton.nightcap-mac
readonly programs=(nightcap nightcap-updater)
readonly helpers=(nightcap_launcher nightcap_webview_helper)
readonly libcxx=lib/nightcap/darwin-root/usr/lib/libc++.1.dylib
readonly catalog=share/nightcap/metadata/roblox_compatibility.json

die() {
  printf '[anylinux] error: %s\n' "$*" >&2
  exit 1
}

say() {
  printf '[anylinux] %s\n' "$*" >&2
}

appimage_path() {
  local path="$1"
  [[ -n "${path}" ]] || die "--appimage is required"
  [[ "${path}" != *$'\n'* && "${path}" != *$'\r'* ]] || die "unsafe output path"
  [[ ! -L "${path}" ]] || die "refusing symlink output"
  path="$(realpath -m -- "${path}")"
  [[ "${path}" == *.AppImage && ! -d "${path}" ]] || die "output must be an AppImage file"
  printf '%s\n' "${path}"
}

find_tools() {
  local name
  packager="${NIGHTCAP_ANYLINUX_PACKAGER:-quick-sharun}"
  appimagetool="${NIGHTCAP_ANYLINUX_APPIMAGETOOL:-appimagetool}"
  for name in cmake readelf realpath "${packager}" "${appimagetool}"; do
    command -v "${name}" >/dev/null || die "missing required command: ${name}"
  done
  packager="$(realpath -e -- "$(command -v "${packager}")")"
  appimagetool="$(realpath -e -- "$(command -v "${appimagetool}")")"
  export NIGHTCAP_ANYLINUX_PACKAGER="${packager}"
  export NIGHTCAP_ANYLINUX_APPIMAGETOOL="${appimagetool}"
}

make_workdir() {
  local beside
  beside="$(dirname -- "$1")"
  mkdir -p -- "${beside}"
  workdir="$(mktemp -d "${beside}/.nightcap-anylinux.XXXXXX")"
  trap 'rm -rf -- "${workdir}"' EXIT
}
