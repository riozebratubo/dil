#!/usr/bin/env bash
# Launches every built simulator app on a named simulator, in each orientation, and takes `simctl io screenshot`s
# (the counterpart of tools/macos/mac-shots.sh):
#
#   tools/ios/sim-shots.sh [--sim "iPhone 17 Pro"]... [--wait SECONDS] [--orientation portrait|landscape]... [app...]
#
# Reads out/<app>-ios-sim/<App>.app (build.sh --platform ios); writes out/ios-shots/<simulator>/<app>-<orientation>.png.
# A landscape shot is the simulator's own frame buffer, which simctl saves in the device's portrait orientation (the picture
# is turned on its side; which way depends on the device), so it is kept as it came. Default simulators: iPhone 17 Pro and iPad Pro 11-inch (M5); default orientations: portrait and landscape. An app that does
# not stay up (the process is gone when the screenshot is due) is reported and its picture is not kept. Apps are shot one at a
# time, the log of each beside it (.log). Renders through OpenGL ES in the simulator of a machine with no GPU.
set -uo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
sims=() orients=() wait=7 names=()
while [ $# -gt 0 ]; do
    case "$1" in
        --sim) sims+=("$2"); shift 2 ;;
        --wait) wait="$2"; shift 2 ;;
        --orientation) orients+=("$2"); shift 2 ;;
        *) names+=("$1"); shift ;;
    esac
done
[ ${#sims[@]} -gt 0 ] || sims=("iPhone 17 Pro" "iPad Pro 11-inch (M5)")
[ ${#orients[@]} -gt 0 ] || orients=(portrait landscape)
ok=0 bad=0
for sim in "${sims[@]}"; do
    # One simulator at a time: a booted iPhone and iPad together make a small VM crawl, so the others are shut down first.
    xcrun simctl shutdown all >/dev/null 2>&1
    "$root/tools/ios/sim.sh" boot "$sim" || continue
    u="$("$root/tools/ios/sim.sh" udid "$sim")"
    dir="$root/out/ios-shots/$(echo "$sim" | tr -c 'A-Za-z0-9\n' '-' | sed 's/-*$//')"; mkdir -p "$dir"
    for app in "$root"/out/*-ios-sim/*.app; do
        [ -d "$app" ] || continue
        name="$(basename "$(dirname "$app")")"; name="${name%-ios-sim}"
        if [ ${#names[@]} -gt 0 ]; then case " ${names[*]} " in *" $name "*) ;; *) continue ;; esac; fi
        id="$(/usr/libexec/PlistBuddy -c 'Print CFBundleIdentifier' "$app/Info.plist")"
        xcrun simctl terminate "$u" "$id" >/dev/null 2>&1
        xcrun simctl install "$u" "$app" >/dev/null 2>&1 || { echo "$name: install failed on $sim"; bad=$((bad+1)); continue; }
        for o in "${orients[@]}"; do
            out="$dir/$name-$o.png"
            [ -n "${FORCE:-}" ] || [ ! -s "$out" ] || { ok=$((ok+1)); continue; }
            xcrun simctl terminate "$u" "$id" >/dev/null 2>&1
            xcrun simctl launch --console "$u" "$id" --orientation "$o" >"$dir/$name-$o.log" 2>&1 &
            lp=$!
            # The console-attached launch lives as long as the app does: wait a moment for it to be up, then `wait` so the app
            # has drawn (the first launch after an install is slow, so there is a floor of a few seconds on top).
            sleep "$wait"
            up=0; kill -0 "$lp" 2>/dev/null && up=1
            if [ "$up" = 1 ]; then
                xcrun simctl io "$u" screenshot "$out" >/dev/null 2>&1 && { ok=$((ok+1)); echo "$name  $sim  $o -> ${out#$root/}"; } || bad=$((bad+1))
            else
                echo "$name: not running after ${wait}s on $sim ($o) -- see ${dir#$root/}/$name-$o.log"; bad=$((bad+1))
            fi
            xcrun simctl terminate "$u" "$id" >/dev/null 2>&1
            kill $lp >/dev/null 2>&1; wait $lp 2>/dev/null
        done
    done
done
xcrun simctl shutdown all >/dev/null 2>&1
echo "$ok shot(s), $bad problem(s)"
[ $bad = 0 ]
