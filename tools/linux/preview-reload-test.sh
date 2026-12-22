#!/usr/bin/env bash
# Hot reload, N times in a row (the Mac too): edits a string in
# samples/demo/main_screen.dil, waits for the preview to rebuild ui_reload.so (libui_reload.dylib on the Mac) and
# swap it in, takes the reloaded screen's picture, and checks it changed from the last one. The file is put back
# however the run ends.
#
#   tools/linux/preview-reload-test.sh [N]     (default 20; the preview must be built: tools/preview.sh --project samples/demo --build-only)
#
# Runs the preview on $WAYLAND_DISPLAY (or $DISPLAY); point it at a private compositor, not your desktop's.
set -uo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
n="${1:-20}"
dil="$root/samples/demo/main_screen.dil"
exe="$root/build/linux-$(uname -m)-demo/dil-preview/bin/dil-preview"
# The Mac: the Mac build directory tools/preview.sh uses; the reload unit is libui_reload.dylib.
[ "$(uname -s)" = Darwin ] && exe="$root/build/macos-demo-$(uname -m)/dil-preview/bin/dil-preview"
work="$root/build/reload-test"
needle='text: "back to top"'
[ -x "$exe" ] || { echo "no preview at $exe" >&2; exit 1; }
grep -q "$needle" "$dil" || { echo "$dil no longer has $needle" >&2; exit 1; }
rm -rf "$work"; mkdir -p "$work"
cp "$dil" "$work/main_screen.dil.orig"
restore() { cp "$work/main_screen.dil.orig" "$dil"; }
trap restore EXIT

(cd "$(dirname "$exe")" && exec "$exe" --no-font-pull --shot-each-reload "$work/shot" --exit-after-reloads "$n") > "$work/preview.log" 2>&1 &
pid=$!
for i in $(seq 1 120); do grep -q "save one to reload" "$work/preview.log" && break; sleep 0.5; done
grep -q "save one to reload" "$work/preview.log" || { echo "the preview did not start"; cat "$work/preview.log"; kill $pid; exit 1; }
sleep 1

fail=0 prev=""
for i in $(seq 1 "$n"); do
    sed "s|$needle|text: \"back to top $i\"|" "$work/main_screen.dil.orig" > "$dil"
    shot="$work/shot.$i.bmp"
    for t in $(seq 1 600); do [ -f "$shot" ] && break; kill -0 $pid 2>/dev/null || break; sleep 0.2; done
    if [ ! -f "$shot" ]; then
        if kill -0 $pid 2>/dev/null; then why="still running"; else wait $pid; why="exited with $?"; fi
        echo "reload $i: no picture (the preview $why)"; fail=$((n - i + 1)); break
    fi
    sleep 0.3
    sum="$(md5sum "$shot" | cut -d' ' -f1)"
    secs="$(grep -o 'reloaded in [0-9.]* s' "$work/preview.log" | sed -n "${i}p")"
    if [ -n "$prev" ] && [ "$sum" = "$prev" ]; then
        echo "reload $i: $secs -- the picture did not change"; fail=$((fail + 1))
    else
        echo "reload $i: $secs -- picture changed"
    fi
    prev="$sum"
done
for t in $(seq 1 50); do kill -0 $pid 2>/dev/null || break; sleep 0.2; done
kill $pid 2>/dev/null; sleep 1; kill -9 $pid 2>/dev/null
grep -E "reload failed|crash" "$work/preview.log" | head -5
echo "$((n - fail)) of $n reloads changed the picture"
exit $fail
