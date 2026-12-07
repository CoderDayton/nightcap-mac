#!/usr/bin/env bash
# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Sets the release version in CMakeLists.txt, the Arch PKGBUILD and the metainfo.
# CHANGELOG.md is written by hand.
set -euo pipefail

usage() {
  cat >&2 <<EOF
usage: $0 X.Y.Z [--date YYYY-MM-DD] [--summary TEXT]
  --date     release date for the metainfo (default today)
  --summary  one-line note for app stores, added to a new metainfo release
EOF
  exit 2
}
die() {
  echo "bump-version: $*" >&2
  exit 1
}

(($#)) || usage
version=$1
shift
date=$(date +%F) summary=''
while (($#)); do
  case $1 in
    --date) (($# >= 2)) || usage; date=$2; shift 2 ;;
    --summary) (($# >= 2)) || usage; summary=$2; shift 2 ;;
    *) usage ;;
  esac
done
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || die "version '$version' is not X.Y.Z"
[[ $date =~ ^[0-9]{4}-[0-9]{2}-[0-9]{2}$ ]] || die "date '$date' is not YYYY-MM-DD"

root=$(git -C "$(dirname "$(realpath "$0")")" rev-parse --show-toplevel)
cmake=$root/CMakeLists.txt
pkgbuild=$root/packaging/arch/PKGBUILD
metainfo=$root/packaging/desktop/io.github.CoderDayton.nightcap-mac.metainfo.xml.in

# The first indented VERSION line is project()'s.
sed -i -E "0,/^  VERSION [0-9]+\.[0-9]+\.[0-9]+$/s//  VERSION $version/" "$cmake"
sed -i -E "s/^pkgver=.*/pkgver=$version/; s/^pkgrel=.*/pkgrel=1/" "$pkgbuild"

if grep -q "<release version=\"$version\"" "$metainfo"; then
  sed -i -E "s|<release version=\"${version//./\\.}\" date=\"[^\"]*\"|<release version=\"$version\" date=\"$date\"|" "$metainfo"
else
  note=${summary//'&'/'&amp;'}
  note=${note//'<'/'&lt;'}
  note=${note//'>'/'&gt;'}
  NOTE=$note awk -v v="$version" -v d="$date" '
    { print }
    /^  <releases>$/ && !done {
      if (ENVIRON["NOTE"] != "") {
        print "    <release version=\"" v "\" date=\"" d "\">"
        print "      <description>"
        print "        <p>" ENVIRON["NOTE"] "</p>"
        print "      </description>"
        print "    </release>"
      } else {
        print "    <release version=\"" v "\" date=\"" d "\"/>"
      }
      done = 1
    }' "$metainfo" >"$metainfo.new"
  mv "$metainfo.new" "$metainfo"
fi

grep -q "^  VERSION $version$" "$cmake" || die "CMakeLists.txt has no project VERSION line to set"
grep -q "^pkgver=$version$" "$pkgbuild" || die "PKGBUILD has no pkgver line to set"
grep -q "<release version=\"$version\" date=\"$date\"" "$metainfo" || die "metainfo has no <releases> list to add to"
echo "version $version ($date) set in CMakeLists.txt, packaging/arch/PKGBUILD and the metainfo"
grep -qE "^## ${version//./\\.} - " "$root/CHANGELOG.md" || echo "CHANGELOG.md still needs a '## $version - $date' section"
