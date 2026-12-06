#!/usr/bin/env bash
# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Prints the CI cache key for the Flatpak's dependency modules (everything before `nightcap`).
# It changes only with what shapes their build: the manifest above the nightcap module (finish-args
# aside), the SDK, runtime and SDK extension commits, and flatpak-builder's version.
set -euo pipefail

manifest=${1:?usage: deps-cache-key.sh MANIFEST}
remote=${NIGHTCAP_FLATPAK_REMOTE:-flathub}

field() { awk -v key="$1:" '$1 == key { gsub(/["\047]/, "", $2); print $2; exit }' "$manifest"; }
commit() { flatpak remote-info --user -c "$remote" "$1"; }

sdk=$(field sdk)
runtime=$(field runtime)
branch=$(field runtime-version)
extension_branch=$(flatpak remote-info --user -m "$remote" "$sdk//$branch" |
  awk -F' *= *' '/^\[/ { in_sdk = ($0 == "[Extension org.freedesktop.Sdk.Extension]") } in_sdk && $1 == "version" { print $2; exit }')

[[ -n $sdk && -n $runtime && -n $branch && -n $extension_branch ]] || { echo "deps-cache-key: cannot read $manifest" >&2; exit 1; }

refs=("$sdk//$branch" "$runtime//$branch")
mapfile -t extensions < <(awk '/^sdk-extensions:/ { on = 1; next } /^[^ ]/ { on = 0 } on && $1 == "-" { print $2 }' "$manifest")
for extension in "${extensions[@]}"; do refs+=("$extension//$extension_branch"); done
inputs=$(awk '
  /^  - name: nightcap$/ { exit }
  /^[^ #-]/ { skip = ($0 ~ /^finish-args:/) }
  !skip
' "$manifest")
for ref in "${refs[@]}"; do inputs+=$'\n'"$ref $(commit "$ref")"; done
inputs+=$'\n'$(flatpak-builder --version)
# Where builds read the manifest names flatpak-builder's cache, so a move there needs a fresh cache.
inputs+=$'\n'$(sha256sum <"$(dirname "${BASH_SOURCE[0]}")/pin-manifest.sh")

printf 'flatpak-deps-%s\n' "$(printf '%s\n' "$inputs" | sha256sum | cut -c1-16)"
