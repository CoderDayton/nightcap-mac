#!/usr/bin/env bash
# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail

generator=$1
build=/tmp/build
export HOME=/tmp/home NIGHTCAP_APPLE_OSS=/cache/apple-oss
mkdir -p "$HOME"
git config --global --add safe.directory '*'

# Read by this configure and by the libc++ one under it.
[[ ${NIGHTCAP_CCACHE:-1} == 0 ]] || export CMAKE_C_COMPILER_LAUNCHER=ccache CMAKE_CXX_COMPILER_LAUNCHER=ccache

cmake -S /src -B "$build" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX=/usr \
  -DCMAKE_INSTALL_LIBDIR=lib \
  -DBUILD_TESTING=OFF \
  -DNIGHTCAP_SDL=ON \
  -DNIGHTCAP_CURL=ON \
  -DNIGHTCAP_UI=ON \
  -DNIGHTCAP_WEBVIEW=ON \
  -DNIGHTCAP_LLVM_SOURCE_DIR=/cache/llvm-project | tee /tmp/configure.log
if grep -E 'not built|disabled:|not translated|holds only the dialogs' /tmp/configure.log; then
  echo "package.sh: the package would miss the parts listed above" >&2
  exit 1
fi

cmake --build "$build" -j"${JOBS:-$(nproc)}"
[[ ${NIGHTCAP_CCACHE:-1} == 0 ]] || ccache --show-stats
cpack --config "$build/CPackConfig.cmake" -G "$generator" -B /tmp/pkg

shopt -s nullglob
for file in /tmp/pkg/*.deb /tmp/pkg/*.rpm; do
  name=${file##*/}
  cp "$file" "/out/$name"
  (cd /out && sha256sum "$name" > "$name.sha256")
  echo "wrote /out/$name"
done
