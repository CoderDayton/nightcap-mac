#!/usr/bin/env bash
# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

set -Eeuo pipefail
umask 022

here="$(cd -P -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=packaging/appimage/common.sh
source "${here}/common.sh"

usage() {
  cat <<'EOF'
Usage: packaging/appimage/build.sh --build-dir DIR --appimage FILE [--system-install]

Turns a Release build configured with -DCMAKE_INSTALL_PREFIX=/usr into an
AppImage. The build is installed, quick-sharun collects its libraries, and
quick-sharun --make-appimage writes FILE. Needs an Arch Linux host.

The install goes to a staging folder that bubblewrap lays over /usr read-only,
so the host's /usr is never written.

  --system-install  Install straight into /usr instead. Only accepted as root
                    inside a Docker or Podman container.

Environment:
  NIGHTCAP_ANYLINUX_PACKAGER      quick-sharun to use
  NIGHTCAP_ANYLINUX_APPIMAGETOOL  appimagetool to use
  NIGHTCAP_ANYLINUX_SHARUN        local sharun binary, instead of a download
  NIGHTCAP_ANYLINUX_C_SOURCE      local anylinux.c, instead of a download
EOF
}

build_dir=""
output=""
system_install=false

while (( $# > 0 )); do
  case "$1" in
    --build-dir)
      (( $# >= 2 )) || die "$1 requires a path"
      build_dir="$2"
      shift 2
      ;;
    --appimage)
      (( $# >= 2 )) || die "$1 requires a path"
      output="$2"
      shift 2
      ;;
    --system-install)
      system_install=true
      shift
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    *)
      die "unknown option: $1"
      ;;
  esac
done

output="$(appimage_path "${output}")"
find_tools

[[ -n "${build_dir}" ]] || die "--build-dir is required"
build_dir="$(realpath -e -- "${build_dir}")"
[[ -f "${build_dir}/cmake_install.cmake" ]] || die "build directory has no CMake installation rules"

if [[ "${system_install}" == true ]]; then
  [[ -f /.dockerenv || -f /run/.containerenv ]] ||
    die "--system-install is only allowed in a disposable container"
  [[ "$(id -u)" == 0 ]] || die "container installation requires root"
  env -u DESTDIR cmake --install "${build_dir}" --prefix /usr
  exec "${BASH}" "${here}/deploy.sh" "${output}"
fi

command -v bwrap >/dev/null || die "bwrap is required for a private /usr install"
make_workdir "${output}"
output_dir="$(dirname -- "${output}")"
DESTDIR="${workdir}/install" cmake --install "${build_dir}" --prefix /usr
bwrap --die-with-parent \
  --ro-bind / / \
  --dev-bind /dev /dev \
  --proc /proc \
  --overlay-src /usr --overlay-src "${workdir}/install/usr" --ro-overlay /usr \
  --bind "${output_dir}" "${output_dir}" \
  --bind /tmp /tmp \
  -- "${BASH}" "${here}/deploy.sh" "${output}"
