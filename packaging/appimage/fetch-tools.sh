#!/usr/bin/env bash
# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail

[[ $# == 1 ]] || { echo "usage: $0 DIR   (prints the environment for build.sh)" >&2; exit 2; }
dir=$1
mkdir -p "$dir"
dir=$(realpath "$dir")

anylinux=https://raw.githubusercontent.com/pkgforge-dev/Anylinux-AppImages/2a025cef14483c5bc2a75b479071f4d5c58a906f
tools=(
  "quick-sharun $anylinux/useful-tools/quick-sharun.sh fa66d0189e1e87df781c049dfb23cbb1e753786056f693a4483d6d3af61e7ee1"
  "anylinux.c $anylinux/useful-tools/lib/anylinux.c f50650ad96d177559bdd0737df509fa20bd4af08887631c738fc1f31bfac185f"
  "sharun https://github.com/pkgforge-dev/Anylinux-sharun/releases/download/2.2.6/sharun-x86_64 a4d51752f9861b4870ca529fea04087310b28f8943cc55b99a95b777d4db92ec"
  "appimagetool https://github.com/pkgforge-dev/appimagetool/releases/download/0.3.3/appimagetool-x86_64-linux 0d01a4e2628efc897be9663f0faeed6a171e1851270b4e1ce4c22434a36ecebd"
  "uruntime https://github.com/VHSgunzo/uruntime/releases/download/v0.5.9/uruntime-appimage-dwarfs-lite-x86_64 cef962c299f2fa19b2b3cdf2fa1565ee8541796cc89b9a97a591f94041e8b083"
  "mkdwarfs https://github.com/mhx/dwarfs/releases/download/v0.15.6/dwarfs-universal-0.15.6-Linux-x86_64 50891c38ba359db8271819a6cbf6aaa8068681523f0c4f2b8242007a45edaa28"
)

for entry in "${tools[@]}"; do
  read -r name url sum <<<"$entry"
  if ! echo "$sum  $dir/$name" | sha256sum -c --status --strict 2>/dev/null; then
    curl -fsSL --retry 3 -o "$dir/$name.part" "$url"
    echo "$sum  $dir/$name.part" | sha256sum -c --status --strict || { echo "$name: checksum mismatch" >&2; exit 1; }
    mv "$dir/$name.part" "$dir/$name"
  fi
  [[ $name == *.c ]] || chmod 0755 "$dir/$name"
done

cat <<EOF
NIGHTCAP_ANYLINUX_PACKAGER=$dir/quick-sharun
NIGHTCAP_ANYLINUX_APPIMAGETOOL=$dir/appimagetool
NIGHTCAP_ANYLINUX_SHARUN=$dir/sharun
NIGHTCAP_ANYLINUX_C_SOURCE=$dir/anylinux.c
RUNTIME=$dir/uruntime
DWARFS_CMD=$dir/mkdwarfs
EOF
