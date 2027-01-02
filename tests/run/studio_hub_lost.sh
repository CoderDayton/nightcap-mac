#!/bin/sh
# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later
#
# studio_hub_lost.sh <nightcap> <studio_hub_lost fixture> <folder>
# Runs the fixture's two windows, and meanwhile ends Studio's messaging process every way it can go.
set -u
nightcap=$1
fixture=$2
run=$3
program=$run/RobloxStudio.app/Contents/MacOS/RobloxStudio

# Only this test's: the user's own Studio may be open.
hubs() {
    for pid in $(pgrep -f '[-]-studio-hub'); do
        grep -qzx "XDG_STATE_HOME=$run/state" "/proc/$pid/environ" 2>/dev/null && echo "$pid"
    done
}

# The file it listens on, by the socket it has open.
socket_of() {
    for fd in "/proc/$1/fd"/*; do
        number=$(readlink "$fd" | sed -n 's/^socket:\[\(.*\)\]$/\1/p')
        [ -n "$number" ] && awk -v number="$number" '$7 == number && $8 ~ /mach\.sock$/ { print $8 }' /proc/net/unix
    done | head -n 1
}

wait_for() {
    tries=0
    until grep -q "$1" "$run/out" || ! kill -0 "$studio" 2>/dev/null || [ $tries -ge 300 ]; do
        sleep 0.1
        tries=$((tries + 1))
    done
}

rm -rf -- "$run"
mkdir -p "$run/RobloxStudio.app/Contents/MacOS"
cp "$fixture" "$program" || exit 1
"$nightcap" --headless "$program" >"$run/out" 2>&1 &
studio=$!
wait_for 'second: talking'
for _ in 1 2 3; do
    for pid in $(hubs); do kill -9 "$pid" && echo 'killed'; done
    sleep 1.5
    echo "running: $(hubs | wc -l)"
done
for pid in $(hubs); do
    socket=$(socket_of "$pid")
    [ -n "$socket" ] && rm -f -- "$socket" && echo 'deleted the socket'
done
sleep 2.5
echo "running: $(hubs | wc -l)"
wait "$studio"
echo "ended: $?"
cat "$run/out"
sleep 2
echo "left running: $(hubs | wc -l)"
