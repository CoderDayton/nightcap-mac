#!/usr/bin/env bash
# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail

repo_slug=CoderDayton/nightcap-mac
app_id=io.github.CoderDayton.nightcap-mac
pages=https://coderdayton.github.io/nightcap-mac
sign_key=${NIGHTCAP_FLATPAK_GPG_KEY:-E9E8B4569F5AED3F2C3C1EDA0CBE52904180072E}
flathub_repo=https://dl.flathub.org/repo/flathub.flatpakrepo
aur_key=${NIGHTCAP_AUR_KEY:-$HOME/.ssh/nightcap_aur_ed25519}
release_key=${NIGHTCAP_RELEASE_KEY:-$HOME/.ssh/nightcap_release_ed25519.pem}
all_formats=appimage,arch,deb,rpm,flatpak

usage() {
  cat >&2 <<EOF
usage: $0 --version X.Y.Z [--out DIR] [--only LIST] [--check] [--prebuilt] [--publish]

  --version X.Y.Z  release version; must match CMakeLists.txt and packaging/arch/PKGBUILD
  --out DIR        output folder (default dist/release/X.Y.Z)
  --only LIST      comma list of: $all_formats (default all)
  --check          check versions, changelog and git state, then stop
  --prebuilt       build nothing; every asset (and repo/ for the Flatpak) is already in --out
  --publish        publish once every format is built: draft release, Pages, tag,
                   release, AUR. A rerun resumes after the last finished step.
EOF
  exit 2
}

die() {
  echo "release: $*" >&2
  exit 1
}

warn() {
  echo "release: warning: $*" >&2
}

version='' out='' only=$all_formats publish=0 check_only=0 prebuilt=0
while (($#)); do
  case $1 in
    --version) (($# >= 2)) || usage; version=$2; shift 2 ;;
    --out) (($# >= 2)) || usage; out=$2; shift 2 ;;
    --only) (($# >= 2)) || usage; only=$2; shift 2 ;;
    --check) check_only=1; shift ;;
    --prebuilt) prebuilt=1; shift ;;
    --publish) publish=1; shift ;;
    -h|--help) usage ;;
    *) usage ;;
  esac
done
[[ -n $version ]] || usage
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || die "version '$version' is not X.Y.Z"

here=$(dirname "$(realpath "$0")")
root=$(git -C "$here" rev-parse --show-toplevel)
tag=v$version
[[ -n $out ]] || out=$root/dist/release/$version

declare -A want=()
IFS=, read -ra formats <<<"$only"
for f in "${formats[@]}"; do
  case $f in
    appimage|arch|deb|rpm|flatpak) want[$f]=1 ;;
    *) die "unknown format '$f' in --only (use $all_formats)" ;;
  esac
done
((${#want[@]})) || die "--only is empty"

cmake_version=$(awk '/^[[:space:]]*VERSION[[:space:]]+[0-9]/ { print $2; exit }' "$root/CMakeLists.txt")
pkgbuild_version=$(sed -n 's/^pkgver=//p' "$root/packaging/arch/PKGBUILD")
[[ $cmake_version == "$version" ]] || die "CMakeLists.txt has version '$cmake_version', not $version"
[[ $pkgbuild_version == "$version" ]] || die "packaging/arch/PKGBUILD has pkgver '$pkgbuild_version', not $version"

heading=$(grep -E "^## ${version//./\\.} - " "$root/CHANGELOG.md" | head -n1 || true)
[[ -n $heading ]] || die "CHANGELOG.md has no '## $version - YYYY-MM-DD' section"
changelog_date=${heading##* - }
if [[ $changelog_date == unreleased ]]; then
  ((publish == 0)) || die "CHANGELOG.md section $version is 'unreleased'; set a date before --publish"
  warn "CHANGELOG.md section $version is unreleased"
else
  [[ $changelog_date =~ ^[0-9]{4}-[0-9]{2}-[0-9]{2}$ ]] || die "CHANGELOG.md section $version has bad date '$changelog_date'"
fi

metainfo=$root/packaging/desktop/$app_id.metainfo.xml.in
first_release=$(grep -m1 -oE '<release [^>]*>' < <(sed -n '/<releases>/,$ p' "$metainfo") || true)
meta_version=$(sed -n 's/.*version="\([^"]*\)".*/\1/p' <<<"$first_release")
meta_date=$(sed -n 's/.*date="\([^"]*\)".*/\1/p' <<<"$first_release")
if [[ $meta_version != "$version" ]]; then
  die "metainfo's first <release> is '${meta_version:-none}', not $version"
fi
if [[ $meta_date != "$changelog_date" ]]; then
  if ((publish)); then
    die "metainfo release date '$meta_date' differs from CHANGELOG date '$changelog_date'"
  fi
  warn "metainfo release date '$meta_date' differs from CHANGELOG date '$changelog_date'"
fi

if ((publish)); then
  for f in appimage arch deb rpm flatpak; do
    [[ -n ${want[$f]:-} ]] || die "--publish needs every format; drop --only"
  done
fi

need() {
  command -v "$1" >/dev/null || die "missing tool: $1 ($2)"
}

[[ -r $root/packaging/flatpak/nightcap-mac-flatpak.gpg ]] || die "packaging/flatpak/nightcap-mac-flatpak.gpg is missing"
# Built into every package; without it a release cannot update itself.
public_key=${NIGHTCAP_RELEASE_PUBLIC_KEY:-$root/packaging/release/nightcap-mac-release.pub}
[[ -r $public_key ]] || die "release public key $public_key is missing"

head_sha=$(git -C "$root" rev-parse HEAD)
tag_exists=0
if ((publish)); then
  [[ -z $(git -C "$root" status --porcelain) ]] || die "working tree is not clean"
  git -C "$root" fetch --quiet origin main || die "cannot fetch origin"
  git -C "$root" merge-base --is-ancestor HEAD origin/main || die "HEAD is not on origin/main"
  remote_tag=$(git -C "$root" ls-remote origin "refs/tags/$tag^{}" "refs/tags/$tag") || die "cannot list tags on origin"
  if [[ -n $remote_tag ]]; then
    tagged=$(awk -v t="refs/tags/$tag^{}" '$2 == t { print $1 }' <<<"$remote_tag")
    [[ -n $tagged ]] || tagged=$(awk '{ print $1; exit }' <<<"$remote_tag")
    [[ $tagged == "$head_sha" ]] || die "tag $tag on origin points at ${tagged:0:12}, not HEAD ${head_sha:0:12}"
    tag_exists=1
  fi
fi
((check_only == 0)) || { echo "release: $version checks passed" >&2; exit 0; }

need sha256sum "writes SHA256SUMS"
sign=0
if [[ -r $release_key ]]; then
  need openssl "signs SHA256SUMS"
  sign=1
elif ((publish)); then
  die "release signing key $release_key is not readable; Nightcap only installs signed releases"
else
  warn "no release signing key at $release_key; SHA256SUMS stays unsigned"
fi
if ((prebuilt == 0)); then
  [[ -z ${want[appimage]:-} ]] || need "${NIGHTCAP_ANYLINUX_PACKAGER:-quick-sharun}" "needed for the AppImage; packaging/appimage/fetch-tools.sh gets it"
  [[ -z ${want[arch]:-} ]] || need makepkg "needed for the Arch package"
  if [[ -n ${want[deb]:-} || -n ${want[rpm]:-} ]]; then
    engine=${NIGHTCAP_CONTAINER_ENGINE:-$(command -v podman || command -v docker || true)}
    [[ -n $engine ]] || die "missing tool: podman or docker (needed for the DEB and RPM)"
  fi
  if [[ -n ${want[flatpak]:-} ]]; then
    need flatpak-builder "needed for the Flatpak"
    need flatpak "needed for the Flatpak"
    need gpg "signs the Flatpak repo"
    gpg --batch --list-secret-keys "$sign_key" >/dev/null 2>&1 ||
      die "Flatpak signing key $sign_key is not in the secret keyring"
  fi
fi

# ccache for every CMake build below, libc++ included; NIGHTCAP_CCACHE=0 turns it off.
if ((prebuilt == 0)) && [[ ${NIGHTCAP_CCACHE:-1} != 0 ]] && command -v ccache >/dev/null; then
  export CMAKE_C_COMPILER_LAUNCHER=${CMAKE_C_COMPILER_LAUNCHER:-ccache}
  export CMAKE_CXX_COMPILER_LAUNCHER=${CMAKE_CXX_COMPILER_LAUNCHER:-ccache}
fi

if ((publish)); then
  need gh "needed for the GitHub release"
  need curl "checks the published flatpakref"
  need makepkg "regenerates the AUR .SRCINFO"
  gh auth status >/dev/null 2>&1 || die "gh is not logged in (gh auth login or GH_TOKEN)"
  [[ -r $aur_key ]] || die "AUR key $aur_key is not readable"
fi

mkdir -p "$out"
out=$(realpath "$out")
logs=$out/logs
mkdir -p "$logs"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

step() {
  local name=$1
  shift
  echo "==> $name (log: $logs/$name.log)" >&2
  if [[ ${GITHUB_ACTIONS:-} == true ]]; then
    # Long CI builds would otherwise show nothing until the step ends.
    "$@" 2>&1 | tee "$logs/$name.log" || die "step '$name' failed; log: $logs/$name.log"
  else
    "$@" >"$logs/$name.log" 2>&1 || die "step '$name' failed; log: $logs/$name.log"
  fi
}

# step() runs this left of ||, where set -e is off: each command returns on failure itself.
build_flatpak() {
  local work=$out/.flatpak repo=$out/repo state=${NIGHTCAP_FLATPAK_STATE_DIR:-$out/.flatpak-state}
  rm -rf "$work" "$repo" || return
  mkdir -p "$work" "$state" || return
  local rc=0
  git -C "$root" ls-remote --exit-code --heads origin gh-pages >/dev/null || rc=$?
  case $rc in
    0)
      git -C "$root" fetch --quiet origin gh-pages || return
      git -C "$root" archive --format=tar FETCH_HEAD repo | tar -x -C "$work" || return
      mv "$work/repo" "$repo" || return
      # Git keeps no empty folders, and OSTree can't list refs or commit without these.
      mkdir -p "$repo"/refs/{heads,remotes,mirrors} "$repo"/{tmp/cache,state,extensions} || return
      ;;
    2) ;;
    *) die "cannot list branches on origin" ;;
  esac
  local cache=()
  [[ ${NIGHTCAP_CCACHE:-1} == 0 ]] || cache=(--ccache)
  # Read from the same path the Flatpak dependencies workflow builds from, so its cache applies.
  local manifest try
  manifest=$("$root/packaging/flatpak/pin-manifest.sh" "$state") || return
  # GitHub's release-asset links sometimes arrive expired (HTTP 618); a fresh request gets a new one.
  for try in 1 2 3; do
    flatpak-builder --download-only --state-dir="$state" "$work/build" "$manifest" && break
    ((try < 3)) || return
    echo "release: source download failed, retrying ($try of 3)" >&2
    sleep $((try * 15))
  done
  # CI containers can't start rofiles-fuse; it only guards the build cache, not the output.
  flatpak-builder --force-clean --disable-rofiles-fuse --disable-download "${cache[@]}" --state-dir="$state" --repo="$repo" --user --install-deps-from=flathub \
    --gpg-sign="$sign_key" --default-branch=stable "$work/build" "$manifest" || return
  flatpak build-update-repo --gpg-sign="$sign_key" --generate-static-deltas --prune --prune-depth=3 \
    --title="Nightcap Mac" "$repo" || return
  # Without the repo URL and key, an install from the bundle has no remote and never updates.
  flatpak build-bundle "$repo" "$out/Nightcap-Mac-x86_64.flatpak" "$app_id" stable \
    --runtime-repo="$flathub_repo" --repo-url="$pages/repo/" --gpg-keys="$root/packaging/flatpak/nightcap-mac-flatpak.gpg"
}

if ((prebuilt == 0)); then
  [[ -z ${want[appimage]:-} ]] || step appimage make -C "$root" appimage APPIMAGE="$out/Nightcap-Mac-x86_64.AppImage"
  [[ -z ${want[arch]:-} ]] || step arch make -C "$root" arch DIST="$out"
  [[ -z ${want[deb]:-} ]] || step deb make -C "$root" deb DIST="$out"
  [[ -z ${want[rpm]:-} ]] || step rpm make -C "$root" rpm DIST="$out"
  [[ -z ${want[flatpak]:-} ]] || step flatpak build_flatpak
fi
[[ -z ${want[flatpak]:-} || -d $out/repo ]] || die "expected the Flatpak repo in $out/repo"

assets=()
[[ -z ${want[appimage]:-} ]] || assets+=(Nightcap-Mac-x86_64.AppImage Nightcap-Mac-x86_64.tar.zst)
[[ -z ${want[arch]:-} ]] || assets+=("nightcap-mac-$version-1-x86_64.pkg.tar.zst")
[[ -z ${want[deb]:-} ]] || assets+=("nightcap-mac_${version}-1_amd64.deb")
[[ -z ${want[rpm]:-} ]] || assets+=("nightcap-mac-$version-1.fc44.x86_64.rpm" "nightcap-mac-$version-1.fc45.x86_64.rpm")
[[ -z ${want[flatpak]:-} ]] || assets+=(Nightcap-Mac-x86_64.flatpak)
for a in "${assets[@]}"; do
  [[ -f $out/$a ]] || die "expected asset $a was not produced in $out"
done

write_flatpakref() {
  local key=$root/packaging/flatpak/nightcap-mac-flatpak.gpg
  cat >"$out/nightcap-mac.flatpakrepo" <<EOF
[Flatpak Repo]
Title=Nightcap Mac
Url=$pages/repo/
Homepage=https://github.com/$repo_slug
Comment=Nightcap Mac releases
Description=Signed x86_64 release builds of Nightcap Mac
Icon=$pages/nightcap-mac.svg
GPGKey=$(base64 -w0 "$key")
EOF
  cat >"$out/nightcap-mac.flatpakref" <<EOF
[Flatpak Ref]
Title=Nightcap Mac
Name=$app_id
Branch=stable
Url=$pages/repo/
RuntimeRepo=$flathub_repo
Homepage=https://github.com/$repo_slug
Comment=Roblox's macOS client on Linux
Icon=$pages/nightcap-mac.svg
GPGKey=$(base64 -w0 "$key")
IsRuntime=false
EOF
}

write_flatpakref
assets+=(nightcap-mac.flatpakref)
# releases/latest/download/install.sh is the one-line install.
install -m 0755 "$root/packaging/install/install.sh" "$out/install.sh"
assets+=(install.sh)

# Nightcap's updater installs a download only when its line in SHA256SUMS carries this signature.
signed=()
(cd "$out" && sha256sum -- "${assets[@]}") >"$out/SHA256SUMS"
if ((sign)); then
  rm -f "$out/SHA256SUMS.sig"
  openssl pkeyutl -sign -inkey "$release_key" -rawin -in "$out/SHA256SUMS" -out "$out/SHA256SUMS.sig"
  openssl pkeyutl -verify -pubin -inkey "$public_key" -rawin -in "$out/SHA256SUMS" \
    -sigfile "$out/SHA256SUMS.sig" >/dev/null ||
    die "SHA256SUMS.sig does not verify with $public_key; the signing key does not match it"
  signed=(SHA256SUMS.sig)
fi

awk -v v="$version" '
  $0 ~ "^## " v " - " { on = 1; next }
  on && /^## / { exit }
  on { lines[++n] = $0 }
  END {
    s = 1
    while (s <= n && lines[s] ~ /^[[:space:]]*$/) s++
    while (n >= s && lines[n] ~ /^[[:space:]]*$/) n--
    for (i = s; i <= n; i++) print lines[i]
  }
' "$root/CHANGELOG.md" >"$out/release-notes.md"
[[ -s $out/release-notes.md ]] || die "CHANGELOG.md section $version is empty"

echo
printf '%-52s %10s\n' ASSET SIZE
for f in "${assets[@]}" SHA256SUMS "${signed[@]}" release-notes.md; do
  printf '%-52s %10s\n' "$f" "$(numfmt --to=iec "$(stat -c %s "$out/$f")")"
done

((publish)) || exit 0

publish_pages() {
  echo "==> Pages" >&2
  local site=$tmp/site code
  mkdir -p "$site"
  cp -a "$out/repo" "$site/repo"
  cp "$out/nightcap-mac.flatpakref" "$out/nightcap-mac.flatpakrepo" "$site/"
  cp "$root/packaging/flatpak/nightcap-mac-flatpak.gpg" "$site/"
  cp "$root/packaging/$app_id.svg" "$site/nightcap-mac.svg"
  touch "$site/.nojekyll"
  git -C "$site" init --quiet -b gh-pages
  git -C "$site" add -A
  git -C "$site" \
    -c user.name="$(git -C "$root" config user.name)" \
    -c user.email="$(git -C "$root" config user.email)" \
    commit --quiet -m "Flatpak repo for $version"
  git -C "$root" fetch --quiet "$site" gh-pages
  git -C "$root" push --quiet --force origin FETCH_HEAD:refs/heads/gh-pages
  gh api "repos/$repo_slug/pages" >/dev/null 2>&1 ||
    gh api -X POST "repos/$repo_slug/pages" -f 'source[branch]=gh-pages' -f 'source[path]=/' >/dev/null ||
    die "cannot create the Pages site; turn on Pages for gh-pages in the repo settings and rerun"
  code=$(curl -s -o /dev/null -w '%{http_code}' -L "$pages/nightcap-mac.flatpakref" || true)
  echo "$pages/nightcap-mac.flatpakref answered $code" >&2
  [[ $code == 200 ]] || warn "flatpakref is not served yet (Pages can take minutes)"
}

upload=()
for f in "${assets[@]}" SHA256SUMS "${signed[@]}"; do
  upload+=("$out/$f")
done
draft=$(gh release view "$tag" -R "$repo_slug" --json isDraft -q .isDraft 2>/dev/null || echo missing)
case $draft in
  missing)
    echo "==> draft release" >&2
    gh release create "$tag" -R "$repo_slug" --draft --target "$head_sha" --title "Nightcap Mac $version" \
      --notes-file "$out/release-notes.md" "${upload[@]}"
    draft=true
    ;;
  true)
    echo "==> draft release (uploading again)" >&2
    gh release upload "$tag" -R "$repo_slug" --clobber "${upload[@]}"
    gh release edit "$tag" -R "$repo_slug" --notes-file "$out/release-notes.md"
    ;;
  false) echo "==> release $tag is already published" >&2 ;;
  *) die "cannot read release $tag" ;;
esac

if [[ $draft == true ]]; then
  publish_pages
  if ((tag_exists == 0)); then
    echo "==> tag $tag" >&2
    if local_tag=$(git -C "$root" rev-parse -q --verify "refs/tags/$tag^{commit}"); then
      [[ $local_tag == "$head_sha" ]] || die "local tag $tag points at ${local_tag:0:12}, not HEAD ${head_sha:0:12}"
    else
      git -C "$root" tag -a "$tag" -m "Nightcap Mac $version" "$head_sha"
    fi
    git -C "$root" push origin "refs/tags/$tag"
  fi
  echo "==> publish release" >&2
  gh release edit "$tag" -R "$repo_slug" --draft=false --latest
fi

echo "==> AUR" >&2
pkg=nightcap-mac-$version-1-x86_64.pkg.tar.zst
pkg_sha=$(awk -v f="$pkg" '$2 == f || $2 == "*" f { print $1 }' "$out/SHA256SUMS")
[[ $pkg_sha =~ ^[0-9a-f]{64}$ ]] || die "$pkg is not in SHA256SUMS"
bin_dir=$root/packaging/aur/nightcap-mac-bin
git_dir=$root/packaging/aur/nightcap-mac-git
sed -i \
  -e "s/^pkgver=.*/pkgver=$version/" \
  -e "s/^pkgrel=.*/pkgrel=1/" \
  -e "s/^sha256sums=.*/sha256sums=('$pkg_sha')/" \
  "$bin_dir/PKGBUILD"
# What the -git package's pkgver() gives for the release commit, so the AUR lists the release, not an old version.
git_pkgver=$(git -C "$root" describe --long --tags "$head_sha" | sed 's/^v//; s/-\([0-9]*\)-g/.r\1.g/')
sed -i -e "s/^pkgver=.*/pkgver=$git_pkgver/" -e "s/^pkgrel=.*/pkgrel=1/" "$git_dir/PKGBUILD"
env -C "$bin_dir" makepkg --printsrcinfo >"$bin_dir/.SRCINFO"
env -C "$git_dir" makepkg --printsrcinfo >"$git_dir/.SRCINFO"

echo "==> Nix" >&2
appimage_sha=$(awk '$2 == "Nightcap-Mac-x86_64.AppImage" || $2 == "*Nightcap-Mac-x86_64.AppImage" { print $1 }' "$out/SHA256SUMS")
[[ $appimage_sha =~ ^[0-9a-f]{64}$ ]] || die "Nightcap-Mac-x86_64.AppImage is not in SHA256SUMS"
printf '{\n  "version": "%s",\n  "appimageSha256": "%s"\n}\n' "$version" "$appimage_sha" >"$root/packaging/nix/release.json"

aur_push() {
  local name=$1 src=$2 clone=$tmp/aur-$1
  GIT_SSH_COMMAND="ssh -i $aur_key -o IdentitiesOnly=yes" \
    git clone --quiet "ssh://aur@aur.archlinux.org/$name.git" "$clone"
  if cmp -s "$src/PKGBUILD" "$clone/PKGBUILD" && cmp -s "$src/.SRCINFO" "$clone/.SRCINFO"; then
    echo "$name: AUR copy already matches" >&2
    return 0
  fi
  cp "$src/PKGBUILD" "$src/.SRCINFO" "$clone/"
  git -C "$clone" add PKGBUILD .SRCINFO
  git -C "$clone" commit --quiet -m "Update to $version"
  GIT_SSH_COMMAND="ssh -i $aur_key -o IdentitiesOnly=yes" git -C "$clone" push origin HEAD:master
}

aur_push nightcap-mac-bin "$bin_dir"
aur_push nightcap-mac-git "$git_dir"

cat <<EOF

Released $tag.
The AUR has both packages. packaging/nix/release.json names $version here; the Release workflow pushes it to
main, and a local release has to commit it there. The edited AUR files need no commit.
EOF

