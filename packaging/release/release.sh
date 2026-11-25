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
all_formats=appimage,arch,deb,rpm,flatpak

usage() {
  cat >&2 <<EOF
usage: $0 --version X.Y.Z [--out DIR] [--only LIST] [--publish]

  --version X.Y.Z  release version; must match CMakeLists.txt and packaging/arch/PKGBUILD
  --out DIR        output folder (default dist/release/X.Y.Z)
  --only LIST      comma list of: $all_formats (default all)
  --publish        tag, push, create the GitHub release and update the AUR (needs all formats)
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

version='' out='' only=$all_formats publish=0
while (($#)); do
  case $1 in
    --version) (($# >= 2)) || usage; version=$2; shift 2 ;;
    --out) (($# >= 2)) || usage; out=$2; shift 2 ;;
    --only) (($# >= 2)) || usage; only=$2; shift 2 ;;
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

metainfo=$root/packaging/desktop/$app_id.metainfo.xml
first_release=$(sed -n '/<releases>/,$ p' "$metainfo" | grep -m1 -oE '<release [^>]*>' || true)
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

need sha256sum "writes the .sha256 files"
[[ -z ${want[appimage]:-} ]] || need quick-sharun "needed for the AppImage"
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
[[ -r $root/packaging/flatpak/nightcap-mac-flatpak.gpg ]] || die "packaging/flatpak/nightcap-mac-flatpak.gpg is missing"

if ((publish)); then
  need gh "needed for the GitHub release"
  need curl "checks the published flatpakref"
  need makepkg "regenerates the AUR .SRCINFO"
  [[ $(git -C "$root" rev-parse --abbrev-ref HEAD) == main ]] || die "not on main"
  [[ -z $(git -C "$root" status --porcelain) ]] || die "working tree is not clean"
  git -C "$root" fetch --quiet origin main || die "cannot fetch origin"
  [[ $(git -C "$root" rev-parse HEAD) == "$(git -C "$root" rev-parse origin/main)" ]] || die "HEAD is not origin/main"
  ! git -C "$root" rev-parse -q --verify "refs/tags/$tag" >/dev/null || die "tag $tag exists locally"
  rc=0
  git -C "$root" ls-remote --exit-code --tags origin "refs/tags/$tag" >/dev/null || rc=$?
  case $rc in
    0) die "tag $tag exists on origin" ;;
    2) ;;
    *) die "cannot list tags on origin" ;;
  esac
  gh auth status >/dev/null 2>&1 || die "gh is not logged in (gh auth login)"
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
  "$@" >"$logs/$name.log" 2>&1 || die "step '$name' failed; log: $logs/$name.log"
}

build_flatpak() {
  local work=$out/.flatpak repo=$out/repo
  rm -rf "$work" "$repo"
  mkdir -p "$work"
  local rc=0
  git -C "$root" ls-remote --exit-code --heads origin gh-pages >/dev/null || rc=$?
  case $rc in
    0)
      git -C "$root" fetch --quiet origin gh-pages
      git -C "$root" archive --format=tar FETCH_HEAD repo | tar -x -C "$work"
      mv "$work/repo" "$repo"
      ;;
    2) ;;
    *) die "cannot list branches on origin" ;;
  esac
  flatpak-builder --force-clean --state-dir="$work/state" --repo="$repo" \
    --gpg-sign="$sign_key" --default-branch=stable "$work/build" "$root/packaging/flatpak/$app_id.yml"
  flatpak build-update-repo --gpg-sign="$sign_key" --generate-static-deltas --prune --prune-depth=3 \
    --title="Nightcap Mac" "$repo"
  flatpak build-bundle "$repo" "$out/Nightcap-Mac-x86_64.flatpak" "$app_id" stable \
    --runtime-repo="$flathub_repo"
}

[[ -z ${want[appimage]:-} ]] || step appimage make -C "$root" appimage APPIMAGE="$out/Nightcap-Mac-x86_64.AppImage"
[[ -z ${want[arch]:-} ]] || step arch make -C "$root" arch DIST="$out"
[[ -z ${want[deb]:-} ]] || step deb make -C "$root" deb DIST="$out"
[[ -z ${want[rpm]:-} ]] || step rpm make -C "$root" rpm DIST="$out"
[[ -z ${want[flatpak]:-} ]] || step flatpak build_flatpak

assets=()
[[ -z ${want[appimage]:-} ]] || assets+=(Nightcap-Mac-x86_64.AppImage)
[[ -z ${want[arch]:-} ]] || assets+=("nightcap-mac-$version-1-x86_64.pkg.tar.zst")
[[ -z ${want[deb]:-} ]] || assets+=("nightcap-mac_${version}-1_amd64.deb")
[[ -z ${want[rpm]:-} ]] || assets+=("nightcap-mac-$version-1.fc44.x86_64.rpm" "nightcap-mac-$version-1.fc45.x86_64.rpm")
[[ -z ${want[flatpak]:-} ]] || assets+=(Nightcap-Mac-x86_64.flatpak)
for a in "${assets[@]}"; do
  [[ -f $out/$a ]] || die "expected asset $a was not produced in $out"
done

hash_missing() {
  local a
  for a in "$@"; do
    [[ -f $out/$a.sha256 ]] || (cd "$out" && sha256sum -- "$a" >"$a.sha256")
  done
}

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

hash_missing "${assets[@]}"
write_flatpakref
assets+=(nightcap-mac.flatpakref)
hash_missing nightcap-mac.flatpakref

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
for a in "${assets[@]}"; do
  for f in "$a" "$a.sha256"; do
    printf '%-52s %10s\n' "$f" "$(numfmt --to=iec "$(stat -c %s "$out/$f")")"
  done
done
printf '%-52s %10s\n' release-notes.md "$(numfmt --to=iec "$(stat -c %s "$out/release-notes.md")")"

((publish)) || exit 0

echo "==> tag $tag" >&2
git -C "$root" tag -a "$tag" -m "Nightcap Mac $version"
git -C "$root" push origin "$tag"

echo "==> GitHub release" >&2
upload=()
for a in "${assets[@]}"; do
  upload+=("$out/$a" "$out/$a.sha256")
done
(cd "$root" && gh release create "$tag" --title "Nightcap Mac $version" \
  --notes-file "$out/release-notes.md" "${upload[@]}")

echo "==> AUR" >&2
pkg_sha=$(awk '{ print $1 }' "$out/nightcap-mac-$version-1-x86_64.pkg.tar.zst.sha256")
bin_dir=$root/packaging/aur/nightcap-mac-bin
git_dir=$root/packaging/aur/nightcap-mac-git
sed -i \
  -e "s/^pkgver=.*/pkgver=$version/" \
  -e "s/^pkgrel=.*/pkgrel=1/" \
  -e "s/^sha256sums=.*/sha256sums=('$pkg_sha')/" \
  "$bin_dir/PKGBUILD"
env -C "$bin_dir" makepkg --printsrcinfo >"$bin_dir/.SRCINFO"
env -C "$git_dir" makepkg --printsrcinfo >"$git_dir/.SRCINFO"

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

echo "==> Pages" >&2
site=$tmp/site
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
git -C "$site" push --quiet --force "$(git -C "$root" remote get-url origin)" gh-pages
if ! gh api "repos/$repo_slug/pages" >/dev/null 2>&1; then
  gh api -X POST "repos/$repo_slug/pages" -f 'source[branch]=gh-pages' -f 'source[path]=/' >/dev/null ||
    die "cannot create the Pages site"
fi
code=$(curl -s -o /dev/null -w '%{http_code}' -L "$pages/nightcap-mac.flatpakref" || true)
echo "$pages/nightcap-mac.flatpakref answered $code"
[[ $code == 200 ]] || warn "flatpakref is not served yet (Pages can take minutes, and private repos may not serve it)"

cat <<EOF

Released $tag.
packaging/aur/nightcap-mac-bin and .SRCINFO files are modified in this checkout; commit them.
EOF
