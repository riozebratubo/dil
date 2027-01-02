#!/usr/bin/env bash
# Builds a DIL app as a Linux application (what `build.sh --platform linux` runs).
#
#   tools/linux/build-linux.sh --project DIR --arch x86_64|aarch64 [--variant V] [--clean] [--no-appimage] [--run]
#
# Output: out/<app>-linux-<arch>/ (the binary, dil.assets, libpdfium.so, the .desktop file and the icons)
# and out/<App>-<arch>.AppImage. The binary links only libc, libm, libdl, libpthread and librt against a
# Debian 11 sysroot (tools/linux/make-sysroot.py), so it runs on any glibc distribution from 2020 on.
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"

# The tree these scripts are (a repo clone or an install): an app's CMakeLists.txt takes
# dil-use.cmake from it (apps outside this repository), so it builds against this tree's dil/.
export DIL_ROOT="$root"
. "$root/tools/dil-root.sh"   # clear_moved_dil_build

project='' arch="$(uname -m)" variant='' clean=0 appimage=1 run=0 debug=0 extra=()
while [ $# -gt 0 ]; do
    case "$1" in
        --project) project="$2"; shift 2 ;;
        --arch) arch="$2"; shift 2 ;;
        --variant) variant="$2"; shift 2 ;;
        --clean) clean=1; shift ;;
        --no-appimage) appimage=0; shift ;;
        --run) run=1; shift ;;
        --debug) debug=1; appimage=0; shift ;;   # What DILdbg runs
        *) extra+=("$1"); shift ;;
    esac
done
die() { echo "build-linux: $*" >&2; exit 1; }
[ -d "$project" ] || die "no app project at '$project'"
case "$arch" in x86_64|aarch64) ;; *) die "--arch is x86_64 or aarch64" ;; esac

# An app is named after its folder, unless its CMakeLists.txt says otherwise
# with set(DIL_APP_NAME <name>) -- for a project whose folder has a generic name
# (an app's android and server folders).
dil_app_name() {
    _n="$(sed -nE 's/^[[:space:]]*set\([[:space:]]*DIL_APP_NAME[[:space:]]+"?([A-Za-z0-9_.-]+)"?[[:space:]]*\).*/\1/p' "$1/CMakeLists.txt" 2>/dev/null | head -n 1)"
    if [ -n "$_n" ]; then echo "$_n"; else basename "$1"; fi
}

app="$(dil_app_name "$project")"
app_full="$app${variant:+-$variant}"
build="$root/build/linux-$arch-$app_full"
out="$root/out"
folder="$out/$app_full-linux-$arch"
btype=MinSizeRel
if [ "$debug" = 1 ]; then
    build="$build-debug"
    folder="$out/$app_full-linux-debug"
    btype=Debug
    extra+=(-DDIL_DEBUG=ON)
fi

command -v cmake >/dev/null || die "cmake not found (tools/linux/bootstrap.sh)"
command -v ninja >/dev/null || die "ninja not found (tools/linux/bootstrap.sh)"
sysroot="$root/build/sysroot-$arch"
[ -d "$sysroot/usr/include" ] || { echo "making the $arch sysroot (Debian 11) ..."; python3 "$root/tools/linux/make-sysroot.py" "$arch" $([ "$arch" = aarch64 ] && echo --qemu); }

[ "$clean" = 0 ] || rm -rf "$build"
clear_moved_dil_build "$build" "$project"
mkdir -p "$out"

cmake -S "$project" -B "$build" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$root/dil/cmake/linux-clang.cmake" -DDIL_LINUX_ARCH="$arch" -DDIL_LINUX_SYSROOT="$sysroot" "-DCMAKE_TRY_COMPILE_PLATFORM_VARIABLES=DIL_LINUX_ARCH;DIL_LINUX_SYSROOT" \
    -DDIL_APP_VARIANT="$variant" -DCMAKE_BUILD_TYPE=$btype ${extra[@]+"${extra[@]}"}
cmake --build "$build"

id="$(sed -n 's/^#define DIL_LINUX_APP_ID "\(.*\)"/\1/p' "$build/gen/dil_linux_app.h")"
[ -n "$id" ] || die "the build wrote no app id"
bin="$build/$id"
[ -f "$bin" ] || die "no binary at $bin"

# Folders the app ships beside the binary ("name<TAB>dir" a line, from dil_ship()).
ship_folders() {
    [ -f "$build/gen/dil_ship.txt" ] || return 0
    while IFS=$'\t' read -r name dir; do
        [ -n "$name" ] || continue
        [ -d "$dir" ] || die "dil_ship.txt: there is no folder at $dir"
        mkdir -p "$folder/$name"
        cp -R "$dir/." "$folder/$name/"
    done < "$build/gen/dil_ship.txt"
}

# A debug build: the program as built, its .dilmap files, and where it is for DILdbg.
if [ "$debug" = 1 ]; then
    rm -rf "$folder"; mkdir -p "$folder/dilmap"
    cp "$bin" "$folder/$id"
    [ ! -f "$build/dil.assets" ] || cp "$build/dil.assets" "$folder/dil.assets"
    if [ -f "$build/gen/dil_shared_libs.txt" ]; then
        while IFS= read -r so; do [ -n "$so" ] && [ -f "$so" ] && cp "$so" "$folder/"; done < "$build/gen/dil_shared_libs.txt"
    fi
    ship_folders
    find "$build/gen" -name '*.dilmap' -exec cp {} "$folder/dilmap/" \;
    printf '{"program": "%s", "project": "%s"}\n' "$folder/$id" "$project" > "$folder/debug-target.json"
    echo "-> $folder (debug)"
    [ "$run" = 0 ] || exec "$folder/$id"
    exit 0
fi

# Strip a copy (the build directory keeps the symbolised one) and check what it needs from glibc.
rm -rf "$folder"; mkdir -p "$folder"
# The llvm-strip the toolchain file picked (beside clang), else PATH's, else an NDK's. `|| true` on each: under
# pipefail a glob that matches nothing would end the script here without a word.
strip="$(sed -n 's/^CMAKE_STRIP:FILEPATH=//p' "$build/CMakeCache.txt" || true)"
[ -x "$strip" ] || strip="$(command -v llvm-strip || true)"
[ -n "$strip" ] || strip="$(ls "${ANDROID_NDK_HOME:-/nonexistent}"/toolchains/llvm/prebuilt/*/bin/llvm-strip \
    "$HOME"/android-ndk-*/android-ndk-*/toolchains/llvm/prebuilt/*/bin/llvm-strip \
    "$HOME"/Android/Sdk/ndk/*/toolchains/llvm/prebuilt/*/bin/llvm-strip 2>/dev/null | tail -1 || true)"
[ -n "$strip" ] || die "llvm-strip not found (apt install llvm)"
"$strip" --strip-all -o "$folder/$id" "$bin"
chmod 755 "$folder/$id"
"$root/tools/linux/check-glibc.sh" "$folder/$id"
[ ! -f "$build/dil.assets" ] || cp "$build/dil.assets" "$folder/dil.assets"
# Shared libraries that sit beside the binary (libpdfium.so, rpath $ORIGIN).
if [ -f "$build/gen/dil_shared_libs.txt" ]; then
    while IFS= read -r so; do [ -n "$so" ] && [ -f "$so" ] && cp "$so" "$folder/"; done < "$build/gen/dil_shared_libs.txt"
fi
ship_folders

printf '\n%-28s %10s bytes\n' 'binary (unstripped)' "$(stat -c %s "$bin")"
printf '%-28s %10s bytes\n' 'binary (stripped)' "$(stat -c %s "$folder/$id")"
echo "-> $folder"

# Run with bash, not by its executable bit: the .sh files are committed without it, and a clone
# that missed the chmod would otherwise end here with no AppImage and no word about it.
if [ "$appimage" = 1 ]; then
    bash "$root/tools/linux/make-appimage.sh" "$folder" "$arch" "$build" "$project" "$variant"
fi

if [ "$run" = 1 ]; then
    [ "$arch" = "$(uname -m)" ] || die "--run only runs this machine's architecture"
    exec "$folder/$id"
fi
