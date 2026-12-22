#!/usr/bin/env bash
# A screenshot of each app from its Linux preview (the sibling of tools/windows/preview-shots.ps1), with a
# locked frame clock so animations are caught on the same frame every time. Compare two runs, or a run here with
# one from Windows, with tools/windows/compare-shots.py.
#
#   tools/linux/preview-shots.sh <out dir> [--no-build] [app...]
#
# Runs the preview on $WAYLAND_DISPLAY (or $DISPLAY): point it at a private compositor, not your desktop's
# (gnome-shell --headless --wayland-display=wl-shots ... ; WAYLAND_DISPLAY=wl-shots). On the Mac
# it runs on the desktop, from the Mac build directories tools/preview.sh uses (build/macos-<app>-<arch>).
set -uo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
out="${1:?usage: preview-shots.sh <out dir> [--no-build] [app...]}"; shift
build=1 apps=()
for a in "$@"; do
    case "$a" in --no-build) build=0 ;; *) apps+=("$a") ;; esac
done
[ ${#apps[@]} -gt 0 ] || apps=(blank btprobe demo docpage fetch icons notes pickprobe qry reorderprobe sql winprobe
                              cupertino fluent materialyou)
mkdir -p "$out"; out="$(cd "$out" && pwd)"
arch="$(uname -m)"
mac=0; [ "$(uname -s)" = Darwin ] && mac=1
# No timeout(1) on the Mac: perl's alarm does the same.
command -v timeout >/dev/null || timeout() { local t="$1"; shift; perl -e 'alarm shift; exec @ARGV' "$t" "$@"; }
export DIL_PREVIEW_WORK="${DIL_PREVIEW_WORK:-1600x1000}"
for app in "${apps[@]}"; do
    proj=""
    for d in samples converted; do [ -f "$root/$d/$app/CMakeLists.txt" ] && proj="$root/$d/$app" && break; done
    [ -n "$proj" ] || { printf '%-20s no such app\n' "$app"; continue; }
    dir="$root/build/linux-$arch-$app"
    [ "$mac" = 1 ] && dir="$root/build/macos-$app-$arch"
    bin="$dir/dil-preview/bin"
    if [ "$build" = 1 ]; then
        log="$out/$app.build.log"
        if [ "$mac" = 1 ]; then
            { [ -f "$dir/build.ninja" ] || cmake -S "$proj" -B "$dir" -G Ninja -DCMAKE_BUILD_TYPE=MinSizeRel \
                  -DCMAKE_TOOLCHAIN_FILE="$root/dil/cmake/macos-clang.cmake" -DDIL_MACOS_ARCHS="$arch"; } > "$log" 2>&1
        else
            { [ -f "$dir/build.ninja" ] || "$root/build.sh" --platform linux --no-appimage --project "$proj"; } > "$log" 2>&1
        fi
        cmake --build "$dir" --target preview >> "$log" 2>&1
    fi
    [ -x "$bin/dil-preview" ] || { printf '%-20s BUILD FAILED (%s)\n' "$app" "$out/$app.build.log"; continue; }
    shot="$out/$app.bmp"
    rm -f "$shot"
    # The screen main.cpp runs (run<ui::X>), not whichever component the registry lists first.
    comp="$(grep -oh 'run<[A-Za-z_:]*>' "$proj/main.cpp" 2>/dev/null | head -1 | sed 's/.*:://; s/>//; s/run<//')"
    (cd "$bin" && timeout 120 ./dil-preview $comp --no-panel --zoom 0.35 --frame-time 16ms --frames 12 --no-watch \
        --no-font-pull --shot "$shot" > "$out/$app.out.txt" 2>&1)
    rc=$?
    printf '%-20s %s  exit %s\n' "$app" "$([ -f "$shot" ] && echo shot || echo 'NO SHOT')" "$rc"
done
