#!/usr/bin/env bash
# Wraps a built app folder as a type-2 AppImage.
#   tools/linux/make-appimage.sh <folder> <arch> <build dir> <project dir> [variant]
#
# AppDir: usr/bin/<id> (+ dil.assets, libpdfium.so), AppRun -> usr/bin/<id>, the .desktop file and icons at the
# root and under usr/share. Packed with mksquashfs (zstd) and the static type-2 runtime, which needs no libfuse2
# on the target (pinned release, SHA-256 in tools/linux/appimage-runtime.sha256, cached in ~/.cache/dil/appimage).
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
folder="$1" arch="$2" build="$3" project="$4" variant="${5:-}"
die() { echo "make-appimage: $*" >&2; exit 1; }

command -v mksquashfs >/dev/null || die "mksquashfs not found (apt install squashfs-tools)"
command -v curl >/dev/null || [ -f "$HOME/.cache/dil/appimage/runtime-$arch" ] || die "curl not found (apt install curl)"
id="$(sed -n 's/^#define DIL_LINUX_APP_ID "\(.*\)"/\1/p' "$build/gen/dil_linux_app.h")"
name="$(sed -n 's/^#define DIL_LINUX_APP_NAME "\(.*\)"/\1/p' "$build/gen/dil_linux_app.h")"
[ -n "$id" ] && [ -f "$folder/$id" ] || die "no built app in $folder"
[ -f "$build/gen/$id.desktop" ] || die "no $build/gen/$id.desktop"

# The folder keeps the .desktop file and the icons too (decision 6).
cp "$build/gen/$id.desktop" "$folder/$id.desktop"
if [ -d "$build/icons" ]; then
    mkdir -p "$folder/icons"
    for d in "$build"/icons/*x*; do
        [ -d "$d" ] || continue
        n="$(basename "$d")"; mkdir -p "$folder/icons/hicolor/$n/apps"; cp "$d/apps/icon.png" "$folder/icons/hicolor/$n/apps/$id.png"
    done
    cp "$build/icons/icon.png" "$folder/$id.png"
fi

# --- the runtime ---------------------------------------------------------------
cache="$HOME/.cache/dil/appimage"; mkdir -p "$cache"
rt="$cache/runtime-$arch"
want="$(awk -v f="runtime-$arch" '$2 == f { print $1 }' "$root/tools/linux/appimage-runtime.sha256")"
if [ ! -f "$rt" ]; then
    echo "fetching the AppImage runtime ($arch) ..."
    curl -fsSL -o "$rt.part" "https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-$arch"
    mv "$rt.part" "$rt"
fi
got="$(sha256sum "$rt" | cut -d' ' -f1)"
[ "$got" = "$want" ] || { rm -f "$rt"; die "runtime-$arch: SHA-256 mismatch (got $got, pinned $want)"; }

# --- the AppDir ------------------------------------------------------------------
appdir="$build/AppDir"
rm -rf "$appdir"; mkdir -p "$appdir/usr/bin" "$appdir/usr/share/applications"
for f in "$folder"/*; do
    case "$f" in */icons|*.desktop|*/"$id.png") ;; *) cp -a "$f" "$appdir/usr/bin/" ;; esac
done
ln -s "usr/bin/$id" "$appdir/AppRun"
cp "$build/gen/$id.desktop" "$appdir/$id.desktop"; cp "$build/gen/$id.desktop" "$appdir/usr/share/applications/"
if [ -d "$build/icons" ]; then
    cp "$build/icons/icon.png" "$appdir/$id.png"; cp "$build/icons/icon.png" "$appdir/.DirIcon"
    for d in "$build"/icons/*x*; do
        [ -d "$d" ] || continue
        n="$(basename "$d")"; mkdir -p "$appdir/usr/share/icons/hicolor/$n/apps"; cp "$d/apps/icon.png" "$appdir/usr/share/icons/hicolor/$n/apps/$id.png"
    done
fi

# --- pack -------------------------------------------------------------------------
out="$root/out"; mkdir -p "$out"
safe="$(printf '%s' "$name" | tr -c 'A-Za-z0-9._-' '-' | sed 's/--*/-/g; s/^-//; s/-$//')"
image="$out/${safe:-$id}${variant:+-$variant}-$arch.AppImage"
rm -f "$build/app.squashfs" "$image"
mksquashfs "$appdir" "$build/app.squashfs" -root-owned -noappend -comp zstd -Xcompression-level 19 -quiet -no-progress >/dev/null
cat "$rt" "$build/app.squashfs" > "$image"
chmod 755 "$image"
printf '%-28s %10s bytes\n' 'AppImage' "$(stat -c %s "$image")"
echo "-> $image"
