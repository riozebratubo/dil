#!/usr/bin/env bash
# Builds the DIL desktop preview for an app and runs it (Linux and the Mac; the sibling of tools/preview.ps1).
#
#   tools/preview.sh --project DIR [--dil-root DIR] [--no-build] [--build-only] [--no-font] [--] [dil-preview options...]
#
# DIR is the app's folder, relative to the current folder or full; nothing is looked up by name, and there
# is no default.
#
# The preview is a host build hanging off the app's Linux build directory as the `preview` target (see
# dil_add_preview() in dil/CMakeLists.txt): build/linux-<arch>-<app>/dil-preview/bin/dil-preview. This
# configures the app for Linux if it has not been (build.sh --platform linux), builds the preview and starts it.
# On the Mac the directory is the Mac build's for this machine's architecture,
# build/macos-<app>-<arch> (what build.sh --platform macos --arch <arch> uses), configured here if it has not
# been -- the app itself is not built.
# Anything not recognised is passed to dil-preview, so its own options are written exactly as it takes them:
#
#   tools/preview.sh --project samples/notes --zoom 0.4
#   tools/preview.sh --project samples/demo --no-build --shot /tmp/demo.bmp
#
# The device's face (Roboto-Regular.ttf) is pulled from an attached phone into build/preview/ the first time,
# so text measures as it does on the phone; without a phone the preview falls back to a system face and says
# so in its title.
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
args_given=("$@") dil_root_env="${DIL_ROOT:-}" dil_root_ours="${DIL_ROOT_SET_BY_SCRIPT:-}" dil_root_arg=''

project="" build=1 run=1 font=1 args=()
while [ $# -gt 0 ]; do
    case "$1" in
        --project)    project="$(cd "$2" && pwd)"; shift 2 ;;
        --dil-root)   dil_root_arg="$2"; shift 2 ;;
        --dil-root=*) dil_root_arg="${1#--dil-root=}"; shift ;;
        --no-build)   build=0; shift ;;
        --build-only) run=0; shift ;;
        --no-font)    font=0; shift ;;
        --)           shift; args+=("$@"); break ;;
        *)            args+=("$1"); shift ;;
    esac
done
[ -n "$project" ] || { echo "preview.sh: name the app: --project DIR, relative to the current folder or full (samples/demo)" >&2; exit 1; }
[ -f "$project/CMakeLists.txt" ] || { echo "preview.sh: no app project at $project" >&2; exit 1; }
# Which DIL checkout (BUILD.md, "Which DIL builds an app"): another one's own preview.sh takes over.
. "$root/tools/dil-root.sh"
dil_root_found="$(resolve_dil_root "$dil_root_arg" "$project" "$root" "$dil_root_env" "$dil_root_ours")" || exit 1
if [ "$dil_root_found" != "$root" ]; then
    echo "dil         $dil_root_found (its tools/preview.sh shows this)"
    rest=()
    while IFS= read -r -d '' a; do rest+=("$a"); done < <(without_dil_root ${args_given[@]+"${args_given[@]}"})
    DIL_ROOT="$dil_root_found" DIL_ROOT_SET_BY_SCRIPT='' exec "$dil_root_found/tools/preview.sh" ${rest[@]+"${rest[@]}"}
fi
# its name as build.sh gives it: set(DIL_APP_NAME <name>) in its CMakeLists.txt, else the folder's
app="$(sed -nE 's/^[[:space:]]*set\([[:space:]]*DIL_APP_NAME[[:space:]]+"?([A-Za-z0-9_.-]+)"?[[:space:]]*\).*/\1/p' "$project/CMakeLists.txt" | head -n 1)"
[ -n "$app" ] || app="$(basename "$project")"
arch="$(uname -m)"
mac=0; [ "$(uname -s)" = Darwin ] && mac=1
if [ "$mac" = 1 ]; then
    dir="$root/build/macos-$app-$arch"
else
    dir="$root/build/linux-$arch-$app"
fi
exe="$dir/dil-preview/bin/dil-preview"

if [ "$font" = 1 ] && [ ! -f "$root/build/preview/Roboto-Regular.ttf" ] && command -v adb >/dev/null; then
    if adb get-state >/dev/null 2>&1; then
        mkdir -p "$root/build/preview"
        adb pull /system/fonts/Roboto-Regular.ttf "$root/build/preview/Roboto-Regular.ttf" >/dev/null 2>&1 || true
    fi
fi

if [ "$build" = 1 ]; then
    clear_moved_dil_build "$dir" "$project"
    if [ ! -f "$dir/build.ninja" ] && [ "$mac" = 1 ]; then
        # The same configure tools/macos/build-macos.sh runs, for one architecture.
        cmake -S "$project" -B "$dir" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$root/dil/cmake/macos-clang.cmake" \
            -DDIL_MACOS_ARCHS="$arch" -DCMAKE_BUILD_TYPE=MinSizeRel
    elif [ ! -f "$dir/build.ninja" ]; then
        "$root/build.sh" --platform linux --no-appimage --project "$project"
    fi
    cmake --build "$dir" --target preview
fi
[ "$run" = 1 ] || exit 0
[ -x "$exe" ] || { echo "preview.sh: no preview at $exe (build it first)" >&2; exit 1; }
exec "$exe" ${args[@]+"${args[@]}"}
