#!/usr/bin/env bash
# Modified by vii from komaruworld/mocktail. See README "About this fork".
# Copyright 2026 Mocktail Project Authors
# SPDX-License-Identifier: Apache-2.0

set -Eeuo pipefail
umask 022

ANYLINUX_DIR="$(cd -P -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
ANYLINUX_BUILD_DIR=""
ANYLINUX_OUTPUT=""
ANYLINUX_WORK=""
ANYLINUX_SYSTEM_INSTALL=false
ANYLINUX_DEPLOY_INSTALLED=false
ANYLINUX_TOOL="${NIGHTCAP_ANYLINUX_PACKAGER:-quick-sharun}"
ANYLINUX_APPIMAGETOOL="${NIGHTCAP_ANYLINUX_APPIMAGETOOL:-appimagetool}"
readonly ANYLINUX_APP_ID=io.github.CoderDayton.nightcap
readonly ANYLINUX_HELPERS=(nightcap_settings nightcap_failure_dialog nightcap_webview_helper)
readonly ANYLINUX_LIBCXX=lib/nightcap/darwin-root/usr/lib/libc++.1.dylib
readonly ANYLINUX_CATALOG=share/nightcap/metadata/roblox_compatibility.json
readonly ANYLINUX_UPSTREAM=https://raw.githubusercontent.com/pkgforge-dev/Anylinux-AppImages/2a025cef14483c5bc2a75b479071f4d5c58a906f

AnyLinuxDie() {
  printf '[anylinux] error: %s\n' "$*" >&2
  exit 1
}

AnyLinuxCleanup() {
  [[ -z "${ANYLINUX_WORK}" ]] || rm -rf -- "${ANYLINUX_WORK}"
}

AnyLinuxUsage() {
  cat <<'EOF'
Usage: packaging/appimage/package.sh --build-dir DIR --appimage FILE [OPTIONS]

Install a Release build configured with -DCMAKE_INSTALL_PREFIX=/usr, let
quick-sharun deploy its libraries, then run quick-sharun --make-appimage.

By default /usr is a private, read-only bubblewrap overlay of a DESTDIR install;
the host installation is never modified. Requires an Arch Linux build host.
  --system-install  Install directly to /usr in a disposable build container.
                    Refused outside Docker/Podman containers.
  --deploy-installed  Internal: package the already prepared /usr installation.

NIGHTCAP_ANYLINUX_PACKAGER and NIGHTCAP_ANYLINUX_APPIMAGETOOL select the tools.
NIGHTCAP_ANYLINUX_SHARUN and NIGHTCAP_ANYLINUX_C_SOURCE select verified local
upstream inputs; quick-sharun itself installs/builds them into the AppDir.
EOF
}

AnyLinuxParseArguments() {
  while (( $# > 0 )); do
    case "$1" in
      --build-dir|--appimage)
        (( $# >= 2 )) || AnyLinuxDie "$1 requires a path"
        if [[ "$1" == --build-dir ]]; then
          ANYLINUX_BUILD_DIR="$2"
        else
          ANYLINUX_OUTPUT="$2"
        fi
        shift 2
        ;;
      --system-install) ANYLINUX_SYSTEM_INSTALL=true; shift ;;
      --deploy-installed) ANYLINUX_DEPLOY_INSTALLED=true; shift ;;
      -h|--help) AnyLinuxUsage; exit 0 ;;
      *) AnyLinuxDie "unknown option: $1" ;;
    esac
  done
  [[ -n "${ANYLINUX_OUTPUT}" ]] || AnyLinuxDie "--appimage is required"
  [[ "${ANYLINUX_OUTPUT}" != *$'\n'* &&
     "${ANYLINUX_OUTPUT}" != *$'\r'* ]] || AnyLinuxDie "unsafe output path"
  [[ ! -L "${ANYLINUX_OUTPUT}" ]] || AnyLinuxDie "refusing symlink output"
  ANYLINUX_OUTPUT="$(realpath -m -- "${ANYLINUX_OUTPUT}")"
  [[ "${ANYLINUX_OUTPUT}" == *.AppImage && ! -d "${ANYLINUX_OUTPUT}" ]] ||
    AnyLinuxDie "output must be an AppImage file"
}

AnyLinuxVerifyInstalled() {
  local entry
  for entry in /usr/bin/nightcap-run /usr/bin/nightcap-updater; do
    [[ -x "${entry}" ]] || AnyLinuxDie "missing installed executable: ${entry}"
  done
  for entry in "${ANYLINUX_HELPERS[@]}"; do
    [[ -x "/usr/lib/nightcap/${entry}" ]] ||
      AnyLinuxDie "missing installed helper: /usr/lib/nightcap/${entry}"
  done
  [[ -r "/usr/${ANYLINUX_LIBCXX}" ]] || AnyLinuxDie "missing the Mach-O libc++"
  [[ -r "/usr/${ANYLINUX_CATALOG}" ]] || AnyLinuxDie "missing the client build catalog"
  LC_ALL=C readelf -l /usr/bin/nightcap-run | grep -q 'ld-linux.*so' ||
    AnyLinuxDie "AnyLinux requires a glibc runtime"
}

AnyLinuxVerifyAppDir() {
  local app_dir="$1" entry
  [[ ! -e "${app_dir}/usr" ]] || AnyLinuxDie "unexpected usr prefix in AppDir"
  for entry in nightcap-run nightcap-updater "${ANYLINUX_HELPERS[@]}"; do
    [[ -x "${app_dir}/bin/${entry}" ]] ||
      AnyLinuxDie "quick-sharun did not deploy ${entry}"
  done
  for entry in WebKitNetworkProcess WebKitWebProcess WebKitGPUProcess; do
    [[ -x "${app_dir}/lib/webkitgtk-6.0/${entry}" ]] ||
      AnyLinuxDie "quick-sharun did not preserve the WebKit process layout: ${entry}"
  done
  [[ -r "${app_dir}/lib/webkitgtk-6.0/injected-bundle/libwebkitgtkinjectedbundle.so" ]] ||
    AnyLinuxDie "missing injected WebKit bundle"
  [[ -f "${app_dir}/AppRun.sh" && -f "${app_dir}/AppRun.lib" ]] ||
    AnyLinuxDie "missing quick-sharun startup hooks"
  cmp -s -- "/usr/${ANYLINUX_LIBCXX}" "${app_dir}/${ANYLINUX_LIBCXX}" ||
    AnyLinuxDie "the Mach-O libc++ was changed or omitted"
  [[ -r "${app_dir}/${ANYLINUX_CATALOG}" ]] ||
    AnyLinuxDie "quick-sharun did not deploy the client build catalog"
}

# quick-sharun rewrites /usr/lib in any binary that names it, but the
# /usr/lib strings in nightcap-run are Darwin install names.
AnyLinuxRestoreInstallNames() {
  local app_dir="$1" hook="$1/bin/01-path-mapping-hardcoded.hook" tmp_lib=""
  [[ -f "${hook}" ]] && tmp_lib="$(sed -n 's/^_tmp_lib=//p' "${hook}")"
  if [[ -n "${tmp_lib}" ]]; then
    sed -i -e "s|/tmp/${tmp_lib}|/usr/lib|g" "${app_dir}/shared/bin/nightcap-run"
  fi
  grep -aq '/usr/lib/libSystem.B.dylib' "${app_dir}/shared/bin/nightcap-run" ||
    AnyLinuxDie "nightcap-run lost its Darwin install names"
}

AnyLinuxDeploy() {
  AnyLinuxVerifyInstalled
  local app_dir="${ANYLINUX_WORK}/AppDir"
  mkdir -p -- "${app_dir}" "${ANYLINUX_WORK}/tmp"
  install -m 0644 -- "${ANYLINUX_DIR}/anylinux.env" "${app_dir}/.env"

  local -a deployment_environment=(
    "APPDIR=${app_dir}" "MAIN_BIN=nightcap-run" "LIB_DIR=/usr/lib"
    "TMPDIR=${ANYLINUX_WORK}/tmp"
    "DESKTOP=/usr/share/applications/${ANYLINUX_APP_ID}.desktop"
    "ICON=/usr/share/icons/hicolor/scalable/apps/${ANYLINUX_APP_ID}.svg"
    "DEPLOY_DATADIR=0" "DEPLOY_LOCALE=0" "DEPLOY_VULKAN=0"
    "STRACE_MODE=1" "STRACE_BINARY=nightcap-run" "STRACE_FLAGS=--help"
    "STRACE_TIME=1"
    "HOOKSRC=${ANYLINUX_UPSTREAM}/useful-tools/hooks"
    "GTK_CLASS_FIX_SOURCE=${ANYLINUX_UPSTREAM}/useful-tools/lib/gtk-class-fix.c"
  )
  if [[ -n "${NIGHTCAP_ANYLINUX_SHARUN:-}" ]]; then
    [[ -x "${NIGHTCAP_ANYLINUX_SHARUN}" ]] || AnyLinuxDie "invalid sharun input"
    deployment_environment+=("SHARUN_LINK=file://$(realpath -e -- "${NIGHTCAP_ANYLINUX_SHARUN}")")
  fi
  if [[ -n "${NIGHTCAP_ANYLINUX_C_SOURCE:-}" ]]; then
    [[ -r "${NIGHTCAP_ANYLINUX_C_SOURCE}" ]] || AnyLinuxDie "invalid anylinux.c input"
    deployment_environment+=("ANYLINUX_LIB_SOURCE=file://$(realpath -e -- "${NIGHTCAP_ANYLINUX_C_SOURCE}")")
  fi
  if [[ -n "${NIGHTCAP_ANYLINUX_SHARUN:-}${NIGHTCAP_ANYLINUX_C_SOURCE:-}" ]] &&
      command -v wget >/dev/null; then
    local downloader_dir="${ANYLINUX_WORK}/download-tools"
    mkdir -p -- "${downloader_dir}"
    cat >"${downloader_dir}/wget" <<'EOF'
#!/usr/bin/env bash
set -Eeuo pipefail
if [[ "$#" == 3 && "$1" == -qO && "$3" == file://* ]]; then
  cp -- "${3#file://}" "$2"
else
  exec "${NIGHTCAP_ANYLINUX_REAL_WGET}" "$@"
fi
EOF
    chmod 0755 -- "${downloader_dir}/wget"
    deployment_environment+=(
      "NIGHTCAP_ANYLINUX_REAL_WGET=$(command -v wget)"
      "PATH=${downloader_dir}:${PATH}"
    )
  fi

  local -a helpers=()
  local helper
  for helper in "${ANYLINUX_HELPERS[@]}"; do
    helpers+=("/usr/lib/nightcap/${helper}")
  done
  printf '[anylinux] deploying the native /usr installation\n' >&2
  env "${deployment_environment[@]}" "${ANYLINUX_TOOL}" \
    /usr/bin/nightcap-run /usr/bin/nightcap-updater "${helpers[@]}" \
    /usr/lib/nightcap /usr/share/nightcap
  AnyLinuxRestoreInstallNames "${app_dir}"
  AnyLinuxVerifyAppDir "${app_dir}"

  env "${deployment_environment[@]}" \
    APPIMAGETOOL="${ANYLINUX_APPIMAGETOOL}" \
    OUTPATH="${ANYLINUX_WORK}/image" \
    OUTNAME="$(basename -- "${ANYLINUX_OUTPUT}")" \
    "${ANYLINUX_TOOL}" --make-appimage
  local result="${ANYLINUX_WORK}/image/$(basename -- "${ANYLINUX_OUTPUT}")"
  [[ -x "${result}" ]] || AnyLinuxDie "quick-sharun did not create the requested AppImage"
  if [[ -n "${UPINFO:-}" ]]; then
    [[ -s "${result}.zsync" ]] || AnyLinuxDie "update information was set but no .zsync was generated"
  fi
  mv -f -- "${result}" "${ANYLINUX_OUTPUT}"
  if [[ -f "${result}.zsync" ]]; then
    mv -fT -- "${result}.zsync" "${ANYLINUX_OUTPUT}.zsync"
  fi
  printf '[anylinux] AppImage ready: %s\n' "${ANYLINUX_OUTPUT}" >&2
}

AnyLinuxMain() {
  AnyLinuxParseArguments "$@"
  local command_name
  for command_name in cmake readelf realpath "${ANYLINUX_TOOL}" "${ANYLINUX_APPIMAGETOOL}"; do
    command -v "${command_name}" >/dev/null ||
      AnyLinuxDie "missing required command: ${command_name}"
  done
  ANYLINUX_TOOL="$(realpath -e -- "$(command -v "${ANYLINUX_TOOL}")")"
  ANYLINUX_APPIMAGETOOL="$(realpath -e -- "$(command -v "${ANYLINUX_APPIMAGETOOL}")")"
  export NIGHTCAP_ANYLINUX_PACKAGER="${ANYLINUX_TOOL}"
  export NIGHTCAP_ANYLINUX_APPIMAGETOOL="${ANYLINUX_APPIMAGETOOL}"
  mkdir -p -- "$(dirname -- "${ANYLINUX_OUTPUT}")"
  ANYLINUX_WORK="$(mktemp -d "$(dirname -- "${ANYLINUX_OUTPUT}")/.nightcap-anylinux.XXXXXX")"
  trap AnyLinuxCleanup EXIT
  if [[ "${ANYLINUX_DEPLOY_INSTALLED}" == true ]]; then
    AnyLinuxDeploy
    return
  fi

  [[ -n "${ANYLINUX_BUILD_DIR}" ]] || AnyLinuxDie "--build-dir is required"
  ANYLINUX_BUILD_DIR="$(realpath -e -- "${ANYLINUX_BUILD_DIR}")"
  [[ -f "${ANYLINUX_BUILD_DIR}/cmake_install.cmake" ]] ||
    AnyLinuxDie "build directory has no CMake installation rules"
  local install_root="${ANYLINUX_WORK}/install"
  if [[ "${ANYLINUX_SYSTEM_INSTALL}" == true ]]; then
    [[ -f /.dockerenv || -f /run/.containerenv ]] ||
      AnyLinuxDie "--system-install is only allowed in a disposable container"
    [[ "$(id -u)" == 0 ]] || AnyLinuxDie "container installation requires root"
    env -u DESTDIR cmake --install "${ANYLINUX_BUILD_DIR}" --prefix /usr
    AnyLinuxDeploy
    return
  fi

  command -v bwrap >/dev/null || AnyLinuxDie "bwrap is required for a private /usr install"
  DESTDIR="${install_root}" cmake --install "${ANYLINUX_BUILD_DIR}" --prefix /usr
  bwrap --die-with-parent --ro-bind / / --dev-bind /dev /dev --proc /proc \
    --overlay-src /usr --overlay-src "${install_root}/usr" --ro-overlay /usr \
    --bind "$(dirname -- "${ANYLINUX_OUTPUT}")" "$(dirname -- "${ANYLINUX_OUTPUT}")" \
    --bind /tmp /tmp \
    -- "${BASH}" "${BASH_SOURCE[0]}" --deploy-installed --appimage "${ANYLINUX_OUTPUT}"
}

if [[ "${BASH_SOURCE[0]}" == "$0" ]]; then
  AnyLinuxMain "$@"
fi
