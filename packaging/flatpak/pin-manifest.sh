#!/usr/bin/env bash
# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Writes the Flatpak manifest to build from, pinned to this checkout, and prints its path.
#
# With --state-dir, flatpak-builder names its build cache after the manifest's absolute path, so the
# dependency cache is reused only when every build reads the manifest from one place: STATE/manifest.
# The pinned copy adds the commit (the build copy of the tree has no .git) and points the nightcap
# module at this checkout by absolute path.
set -euo pipefail

state=${1:?usage: pin-manifest.sh STATE_DIR}
app_id=io.github.CoderDayton.nightcap-mac
root=$(git -C "$(dirname "${BASH_SOURCE[0]}")" rev-parse --show-toplevel)
commit=$(git -C "$root" rev-parse --short=12 HEAD)
manifest=$(realpath -m "$state")/manifest/$app_id.yml

mkdir -p "${manifest%/*}"
sed -e "s|^      - -DNIGHTCAP_WEBVIEW=ON\$|&\n      - -DNIGHTCAP_GIT_COMMIT=$commit|" \
  -e "s|^        path: \.\./\.\.\$|        path: $root|" \
  "$root/packaging/flatpak/$app_id.yml" >"$manifest"
if ! grep -q -e "-DNIGHTCAP_GIT_COMMIT=$commit\$" "$manifest" || ! grep -q -e "^        path: $root\$" "$manifest"; then
  echo "pin-manifest: cannot pin the commit in $manifest" >&2
  exit 1
fi
printf '%s\n' "$manifest"
