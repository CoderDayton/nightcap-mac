#!/usr/bin/env bash
# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail

usage() {
  echo "usage: $0 --distro ubuntu-26.04|fedora-44|fedora-45 --out DIR" >&2
  exit 2
}

distro='' out=''
while (($#)); do
  (($# >= 2)) || usage
  case $1 in
    --distro) distro=$2; shift 2 ;;
    --out) out=$2; shift 2 ;;
    *) usage ;;
  esac
done
[[ -n $distro && -n $out ]] || usage

case $distro in
  ubuntu-*) family=ubuntu generator=DEB ;;
  fedora-*) family=fedora generator=RPM ;;
  *) usage ;;
esac

here=$(dirname "$(realpath "$0")")
root=$(git -C "$here" rev-parse --show-toplevel)
engine=${NIGHTCAP_CONTAINER_ENGINE:-$(command -v podman || command -v docker || true)}
[[ -n $engine ]] || { echo "build.sh: needs podman or docker" >&2; exit 1; }

cache=${XDG_CACHE_HOME:-$HOME/.cache}/nightcap-packages
# One ccache per distro: their compilers differ, so they would never share a hit.
mkdir -p "$out" "$cache/ccache-$distro"
out=$(realpath "$out")
image=nightcap-mac-build:$distro
jobs=${JOBS:-$(($(nproc) < 8 ? $(nproc) : 8))}

if [[ ${engine##*/} == podman ]]; then
  user=(--userns=keep-id)
else
  user=(--user "$(id -u):$(id -g)")
fi

"$engine" build -t "$image" --build-arg "BASE=$family:${distro#*-}" -f "$here/$family.Containerfile" "$here"
"$engine" run --rm "${user[@]}" --memory "${NIGHTCAP_PACKAGE_MEMORY:-10g}" \
  -v "$root:/src:ro" -v "$cache:/cache" -v "$out:/out" \
  -e JOBS="$jobs" -e NIGHTCAP_CCACHE="${NIGHTCAP_CCACHE:-1}" -e CCACHE_DIR="/cache/ccache-$distro" \
  -e CCACHE_MAXSIZE="${CCACHE_MAXSIZE:-2G}" \
  "$image" bash /src/packaging/distro/package.sh "$generator"
