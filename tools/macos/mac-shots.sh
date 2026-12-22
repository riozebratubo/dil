#!/usr/bin/env bash
# Screenshots of every built Mac app, each its own --shot (the frame the app drew, read back from
# its renderer) at a fixed 1024x720-point window, with a fresh data folder so nothing remembered changes it. With
# --windows-shots DIR or --linux-shots DIR, compares them to the other platform's shots (same file names) with
# tools/windows/compare-shots.py. A Retina display gives pictures twice the size: compare on a 1x display.
#   tools/macos/mac-shots.sh [--renderer metal|gl] [--windows-shots DIR] [--linux-shots DIR] [app...]
set -uo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
renderer=metal others=() apps=()
while [ $# -gt 0 ]; do
    case "$1" in
        --renderer) renderer="$2"; shift 2 ;;
        --windows-shots|--linux-shots) others+=("$2"); shift 2 ;;
        *) apps+=("$1"); shift ;;
    esac
done
out="$root/build/mac-shots/$renderer"
mkdir -p "$out"
tmo() { perl -e 'alarm shift; exec @ARGV or die' "$@"; }
fail=0
for d in "$root"/out/*-macos; do
    [ -d "$d" ] || continue
    app="$(basename "$d" | sed 's/-macos$//')"
    if [ ${#apps[@]} -gt 0 ]; then case " ${apps[*]} " in *" $app "*) ;; *) continue ;; esac; fi
    bundle="$(ls -d "$d"/*.app 2>/dev/null | head -1)"
    [ -n "$bundle" ] || continue
    exe="$bundle/Contents/MacOS/$(/usr/libexec/PlistBuddy -c 'Print CFBundleExecutable' "$bundle/Contents/Info.plist")"
    data="$(mktemp -d)"
    if HOME="$data" tmo 120 "$exe" --renderer "$renderer" --size 1024x720 --shot "$out/$app.bmp" --shot-frames 12 \
         > "$out/$app.log" 2>&1; then
        printf '%-20s shot  %s\n' "$app" "$(sed -n 's/.*wrote .*(\(.*\))$/\1/p' "$out/$app.log")"
    else
        printf '%-20s FAIL  (see %s)\n' "$app" "$out/$app.log"; fail=$((fail + 1))
    fi
    rm -rf "$data"
done
for o in ${others[@]+"${others[@]}"}; do
    python3 "$root/tools/windows/compare-shots.py" "$o" "$out" --tolerance 2 --fraction 0.001 || fail=$((fail + 1))
done
echo "shots in $out"
exit $fail
