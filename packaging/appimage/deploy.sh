#!/usr/bin/env bash
# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

set -Eeuo pipefail
umask 022

here="$(cd -P -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=packaging/appimage/common.sh
source "${here}/common.sh"

readonly upstream=https://raw.githubusercontent.com/pkgforge-dev/Anylinux-AppImages/2a025cef14483c5bc2a75b479071f4d5c58a906f
readonly webkit_processes=(WebKitNetworkProcess WebKitWebProcess WebKitGPUProcess)

check_install() {
  local name
  for name in "${programs[@]}"; do
    [[ -x "/usr/bin/${name}" ]] || die "missing installed executable: /usr/bin/${name}"
  done
  for name in "${helpers[@]}"; do
    [[ -x "/usr/lib/nightcap/${name}" ]] || die "missing installed helper: /usr/lib/nightcap/${name}"
  done
  [[ -r "/usr/${libcxx}" ]] || die "missing the Mach-O libc++"
  [[ -r "/usr/${catalog}" ]] || die "missing the client build catalog"
  grep -q 'ld-linux.*so' < <(LC_ALL=C readelf -l /usr/bin/nightcap) || die "AnyLinux requires a glibc runtime"
}

check_appdir() {
  local name
  [[ ! -e "${appdir}/usr" ]] || die "unexpected usr prefix in AppDir"
  for name in "${programs[@]}" "${helpers[@]}"; do
    [[ -x "${appdir}/bin/${name}" ]] || die "quick-sharun did not deploy ${name}"
  done
  for name in "${webkit_processes[@]}"; do
    [[ -x "${appdir}/lib/webkitgtk-6.0/${name}" ]] ||
      die "quick-sharun did not preserve the WebKit process layout: ${name}"
  done
  [[ -r "${appdir}/lib/webkitgtk-6.0/injected-bundle/libwebkitgtkinjectedbundle.so" ]] ||
    die "missing injected WebKit bundle"
  [[ -f "${appdir}/AppRun.sh" && -f "${appdir}/AppRun.lib" ]] || die "missing quick-sharun startup hooks"
  cmp -s -- "/usr/${libcxx}" "${appdir}/${libcxx}" || die "the Mach-O libc++ was changed or omitted"
  [[ -r "${appdir}/${catalog}" ]] || die "quick-sharun did not deploy the client build catalog"
  check_qml_plugins
}

# A QML plugin whose libraries are missing fails only when the launcher imports it.
check_qml_plugins() {
  local plugin needed missing=()
  while IFS= read -r -d '' plugin; do
    while read -r needed; do
      [[ -e "${appdir}/lib/${needed}" ]] || missing+=("${plugin#"${appdir}/lib/"} needs ${needed}")
    done < <(LC_ALL=C readelf -d -- "${plugin}" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p')
  done < <(find "${appdir}/lib/qt6/qml" -name '*.so' -type f -print0)
  (( ${#missing[@]} == 0 )) || die "QML plugins without their libraries: ${missing[*]}"
}

restore_install_names() {
  local binary="${appdir}/shared/bin/nightcap" hook="${appdir}/bin/01-path-mapping-hardcoded.hook" mapped=""
  if [[ -f "${hook}" ]]; then
    mapped="$(sed -n 's/^_tmp_lib=//p' "${hook}")"
  fi
  if [[ -n "${mapped}" ]]; then
    sed -i -e "s|/tmp/${mapped}|/usr/lib|g" "${binary}"
  fi
  grep -aq '/usr/lib/libSystem.B.dylib' "${binary}" || die "nightcap lost its Darwin install names"
}

use_local_inputs() {
  local sharun="${NIGHTCAP_ANYLINUX_SHARUN:-}" source="${NIGHTCAP_ANYLINUX_C_SOURCE:-}" shim="${workdir}/download-tools"
  if [[ -n "${sharun}" ]]; then
    [[ -x "${sharun}" ]] || die "invalid sharun input"
    settings+=("SHARUN_LINK=file://$(realpath -e -- "${sharun}")")
  fi
  if [[ -n "${source}" ]]; then
    [[ -r "${source}" ]] || die "invalid anylinux.c input"
    settings+=("ANYLINUX_LIB_SOURCE=file://$(realpath -e -- "${source}")")
  fi
  [[ -n "${sharun}${source}" ]] || return 0
  command -v wget >/dev/null || return 0
  mkdir -p -- "${shim}"
  printf '%s\n' '#!/usr/bin/env bash' >"${shim}/wget"
  cat >>"${shim}/wget" <<'EOF'
set -Eeuo pipefail
if [[ "$#" == 3 && "$1" == -qO && "$3" == file://* ]]; then
  cp -- "${3#file://}" "$2"
else
  exec "${NIGHTCAP_ANYLINUX_REAL_WGET}" "$@"
fi
EOF
  chmod 0755 -- "${shim}/wget"
  settings+=("NIGHTCAP_ANYLINUX_REAL_WGET=$(command -v wget)" "PATH=${shim}:${PATH}")
}

(( $# == 1 )) || die "usage: deploy.sh FILE.AppImage"
output="$(appimage_path "$1")"
find_tools
make_workdir "${output}"
check_install

appdir="${workdir}/AppDir"
image_name="$(basename -- "${output}")"
mkdir -p -- "${appdir}" "${workdir}/tmp"
install -m 0644 -- "${here}/anylinux.env" "${appdir}/.env"

settings=(
  "APPDIR=${appdir}"
  "MAIN_BIN=nightcap"
  "LIB_DIR=/usr/lib"
  "TMPDIR=${workdir}/tmp"
  "DESKTOP=/usr/share/applications/${app_id}.desktop"
  "ICON=/usr/share/icons/hicolor/scalable/apps/${app_id}.svg"
  "DEPLOY_DATADIR=0"
  "DEPLOY_LOCALE=0"
  "DEPLOY_VULKAN=0"
  "STRACE_MODE=1"
  "STRACE_BINARY=nightcap"
  "STRACE_FLAGS=--help"
  "STRACE_TIME=1"
  "HOOKSRC=${upstream}/useful-tools/hooks"
  "GTK_CLASS_FIX_SOURCE=${upstream}/useful-tools/lib/gtk-class-fix.c"
)
use_local_inputs

# The shader translator dlopens LLVM by the soname built into nightcap; tracing --help never loads it.
llvm_soname="$(grep -aom1 'libLLVM\.so\.[0-9][0-9.]*' /usr/bin/nightcap)" || die "nightcap names no LLVM library"
llvm_soname="${llvm_soname%%$'\n'*}"
extra_libs=("/usr/lib/${llvm_soname}")
[[ -r "${extra_libs[0]}" ]] || die "missing ${extra_libs[0]}"

# VR dlopens the OpenXR loader; bundle it when the build host has it.
if [[ -e /usr/lib/libopenxr_loader.so.1 ]]; then
  extra_libs+=(/usr/lib/libopenxr_loader.so.1)
else
  say "no /usr/lib/libopenxr_loader.so.1; the AppImage uses the host's OpenXR loader"
fi

# quick-sharun copies the whole QML folder but collects libraries only for plugins
# at most six folders down; Kirigami's form styles sit deeper.
mapfile -t -d '' deep_qml < <(find /usr/lib/qt6/qml -mindepth 7 -name '*.so' -type f -print0)
# KWindowSystem loads its X11 or Wayland half at run time; without them the launcher hides its desktop blur switch.
mapfile -t -d '' window_system < <(find /usr/lib/qt6/plugins/kf6/kwindowsystem -name '*.so' -type f -print0 2>/dev/null)

say "deploying the native /usr installation"
env "${settings[@]}" "${packager}" \
  "${programs[@]/#//usr/bin/}" \
  "${helpers[@]/#//usr/lib/nightcap/}" \
  "${extra_libs[@]}" \
  "${deep_qml[@]}" \
  "${window_system[@]}" \
  /usr/lib/nightcap /usr/share/nightcap
restore_install_names
check_appdir
# quick-sharun takes one entry and icon, and refuses a second .desktop at the top. Studio's icon sits beside
# the Player's for the AppImage's menu entry; its entry goes under share/ for Nix, its file type for both.
install -m 0644 -- "/usr/share/icons/hicolor/scalable/apps/${app_id}-studio.svg" "${appdir}/"
install -Dm 0644 -t "${appdir}/share/applications" -- "/usr/share/applications/${app_id}-studio.desktop"
install -Dm 0644 -t "${appdir}/share/mime/packages" -- "/usr/share/mime/packages/${app_id}-studio.xml"

env "${settings[@]}" \
  APPIMAGETOOL="${appimagetool}" \
  OUTPATH="${workdir}/image" \
  OUTNAME="${image_name}" \
  "${packager}" --make-appimage

built="${workdir}/image/${image_name}"
[[ -x "${built}" ]] || die "quick-sharun did not create the requested AppImage"
if [[ -n "${UPINFO:-}" ]]; then
  [[ -s "${built}.zsync" ]] || die "update information was set but no .zsync was generated"
fi
mv -f -- "${built}" "${output}"
if [[ -f "${built}.zsync" ]]; then
  mv -fT -- "${built}.zsync" "${output}.zsync"
fi
say "AppImage ready: ${output}"

# The same AppDir as a tarball, for installers that unpack it instead of running the AppImage.
[[ -x "${appdir}/AppRun" ]] || die "the AppDir has no AppRun"
tarball="${output%.AppImage}.tar.zst"
tar -C "${workdir}" --sort=name --owner=0 --group=0 --numeric-owner \
  --transform "s|^AppDir|${image_name%.AppImage}|" --zstd -cf "${tarball}" AppDir
say "tarball ready: ${tarball}"
