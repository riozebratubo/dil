#!/usr/bin/env bash
# Builds a DIL app as a Mac application (what `build.sh --platform macos` runs).
#
#   tools/macos/build-macos.sh --project DIR [--variant V] [--clean] [--arch universal|arm64|x86_64]
#                              [--sign IDENTITY] [--notarize PROFILE] [--no-zip] [--run] [--dmg]
#                              [--store --installer-sign IDENTITY --profile FILE [--sandbox LIST]
#                                       [--no-encryption|--encryption] [--validate|--upload --api-key ID --api-issuer UUID]]
#
# Output: out/<app>-macos/<App>.app (universal by default: arm64 + x86_64, macOS 12+) and out/<app>-macos.zip
# (ditto, so the signature and symlinks survive). Ad-hoc signed unless --sign names a Developer ID identity,
# which also turns on the hardened runtime with the entitlements the manifest asks for; --notarize submits the
# zip with `xcrun notarytool --keychain-profile PROFILE` and staples the ticket (Q12). --dmg also makes
# out/<app>-macos.dmg, the app beside a link to /Applications, signed and notarized as the app is
# (tools/macos/make-dmg.sh).
#
# --store makes the Mac App Store's package instead, out/<app>-macos-store.pkg: --sign is then the
# distribution identity ("Apple Distribution: ..."), and the app is signed inside the App Sandbox with the
# Mac App Store profile's identifiers (tools/macos/store-macos.sh, which says what each option does).
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"

# The tree these scripts are (a repo clone or an install): an app's CMakeLists.txt takes
# dil-use.cmake from it (apps outside this repository), so it builds against this tree's dil/.
export DIL_ROOT="$root"
. "$root/tools/dil-root.sh"   # clear_moved_dil_build

project='' variant='' clean=0 zip=1 run=0 sign='' notarize='' arch=universal debug=0 extra=()
dmg=0 store=0 installer_sign='' profile='' store_args=()
while [ $# -gt 0 ]; do
    case "$1" in
        --project) project="$2"; shift 2 ;;
        --variant) variant="$2"; shift 2 ;;
        --clean) clean=1; shift ;;
        --no-zip) zip=0; shift ;;
        --run) run=1; shift ;;
        --sign) sign="$2"; shift 2 ;;
        --notarize) notarize="$2"; shift 2 ;;
        --arch) arch="$2"; shift 2 ;;
        --debug) debug=1; zip=0; shift ;;   # What DILdbg runs
        --dmg) dmg=1; shift ;;
        --store) store=1; shift ;;
        --installer-sign) installer_sign="$2"; shift 2 ;;
        --profile) profile="$2"; shift 2 ;;
        --no-encryption|--encryption|--validate|--upload) store_args+=("$1"); shift ;;
        --sandbox|--api-key|--api-issuer) store_args+=("$1" "$2"); shift 2 ;;
        *) extra+=("$1"); shift ;;
    esac
done
die() { echo "build-macos: $*" >&2; exit 1; }
if [ "$store" = 1 ]; then
    [ -n "$sign" ] && [ -n "$installer_sign" ] && [ -n "$profile" ] ||
        die "--store needs --sign (\"Apple Distribution: ...\"), --installer-sign (\"3rd Party Mac Developer Installer: ...\") and --profile (a Mac App Store profile)"
    [ -z "$notarize" ] && [ "$dmg" = 0 ] || die "--store makes the store's package: --notarize and --dmg are for an app handed out outside it"
    [ "$debug" = 0 ] && [ "$run" = 0 ] || die "a --store build is not run or debugged here: its signature runs from TestFlight or the store"
else
    [ -z "$installer_sign$profile" ] && [ ${#store_args[@]} -eq 0 ] || die "--installer-sign, --profile, --sandbox, --no-encryption, --validate and --upload are for --store"
fi
[ -d "$project" ] || die "no app project at '$project'"
case "$arch" in universal) archs="arm64;x86_64" ;; arm64|x86_64) archs="$arch" ;; *) die "--arch is universal, arm64 or x86_64" ;; esac
[ -z "$notarize" ] || [ -n "$sign" ] || die "--notarize needs --sign (a Developer ID Application identity)"

# An app is named after its folder, unless its CMakeLists.txt says otherwise
# with set(DIL_APP_NAME <name>) -- for a project whose folder has a generic name
# (an app's android and server folders).
dil_app_name() {
    _n="$(sed -nE 's/^[[:space:]]*set\([[:space:]]*DIL_APP_NAME[[:space:]]+"?([A-Za-z0-9_.-]+)"?[[:space:]]*\).*/\1/p' "$1/CMakeLists.txt" 2>/dev/null | head -n 1)"
    if [ -n "$_n" ]; then echo "$_n"; else basename "$1"; fi
}

app="$(dil_app_name "$project")"
app_full="$app${variant:+-$variant}"
build="$root/build/macos-$app_full${arch:+-$arch}"
out="$root/out/$app_full-macos"
btype=MinSizeRel
if [ "$debug" = 1 ]; then
    [ "$arch" != universal ] || archs="$(uname -m)"   # one architecture: the one LLDB runs here
    build="$build-debug"
    out="$root/out/$app_full-macos-debug"
    btype=Debug
    extra+=(-DDIL_DEBUG=ON)
fi

command -v cmake >/dev/null || die "cmake not found (tools/macos/bootstrap.sh)"
command -v ninja >/dev/null || die "ninja not found (tools/macos/bootstrap.sh)"
xcrun --find clang >/dev/null 2>&1 || die "Xcode or its command-line tools are missing (xcode-select --install)"

[ "$clean" = 0 ] || rm -rf "$build"
clear_moved_dil_build "$build" "$project"
cmake -S "$project" -B "$build" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$root/dil/cmake/macos-clang.cmake" -DDIL_MACOS_ARCHS="$archs" \
    -DDIL_APP_VARIANT="$variant" -DCMAKE_BUILD_TYPE=$btype ${extra[@]+"${extra[@]}"}
cmake --build "$build"

bundle="$(find "$build" -maxdepth 1 -name '*.app' -type d | head -1)"
[ -n "$bundle" ] || die "the build made no .app"
name="$(basename "$bundle")"
rm -rf "$out"; mkdir -p "$out"
ditto "$bundle" "$out/$name"
dest="$out/$name"
# ditto keeps the build directory's folder date, which is from the first build: Finder shows this one
touch "$dest"
exe="$dest/Contents/MacOS/$(/usr/libexec/PlistBuddy -c 'Print CFBundleExecutable' "$dest/Contents/Info.plist")"

# A debug build: kept as built, ad-hoc signed with get-task-allow so LLDB may attach,
# its .dilmap files beside it, and where the program is for DILdbg.
if [ "$debug" = 1 ]; then
    mkdir -p "$out/dilmap"
    find "$build/gen" -name '*.dilmap' -exec cp {} "$out/dilmap/" \;
    ent="$build/debug.entitlements"
    printf '<?xml version="1.0" encoding="UTF-8"?>\n<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">\n<plist version="1.0"><dict><key>com.apple.security.get-task-allow</key><true/></dict></plist>\n' > "$ent"
    codesign --force --deep --sign - --entitlements "$ent" "$dest"
    printf '{"program": "%s", "project": "%s"}\n' "$exe" "$project" > "$out/debug-target.json"
    echo "-> $dest (debug)"
    [ "$run" = 0 ] || exec "$exe"
    exit 0
fi

# Stripped copies (the build directory keeps the symbols): the executable and what is in Frameworks.
strip -x "$exe"
for f in "$dest"/Contents/Frameworks/*.dylib; do [ -e "$f" ] && strip -x "$f" || true; done

# The Mac App Store's build: store-macos.sh signs the bundle for the sandbox and makes the package (and
# uploads it, when asked).
if [ "$store" = 1 ]; then
    exec bash "$root/tools/macos/store-macos.sh" --app "$dest" --sign "$sign" --installer-sign "$installer_sign" \
        --profile "$profile" --entitlements "$build/gen/entitlements.plist" --out "$root/out/$app_full-macos-store.pkg" \
        ${store_args[@]+"${store_args[@]}"}
fi

# Signing: everything inside first, then the bundle. Ad hoc ('-') unless --sign.
if [ -n "$sign" ]; then
    opts=(--force --timestamp --options runtime --sign "$sign")
    ent="$build/gen/entitlements.plist"
    for f in "$dest"/Contents/Frameworks/*.dylib; do [ -e "$f" ] && codesign "${opts[@]}" "$f"; done
    codesign "${opts[@]}" --entitlements "$ent" "$dest"
else
    for f in "$dest"/Contents/Frameworks/*.dylib; do [ -e "$f" ] && codesign --force --sign - "$f"; done
    codesign --force --sign - "$dest"
fi
codesign --verify --deep --strict "$dest" || die "the signature does not verify"

printf '\n%-28s %s\n' 'slices' "$(lipo -archs "$exe")"
printf '%-28s %10s bytes\n' 'executable (stripped)' "$(stat -f %z "$exe")"
printf '%-28s %10s bytes\n' '.app' "$(du -sk "$dest" | awk '{print $1 * 1024}')"
echo "-> $dest"

# Apple takes a zip to notarize: with --no-zip one is made for that alone, and the .app is stapled.
if [ -n "$notarize" ]; then
    z="$build/notarize.zip"
    rm -f "$z"
    ditto -c -k --sequesterRsrc --keepParent "$dest" "$z"
    xcrun notarytool submit "$z" --keychain-profile "$notarize" --wait
    xcrun stapler staple "$dest"
    rm -f "$z"
fi
if [ "$zip" = 1 ]; then
    z="$root/out/$app_full-macos.zip"
    rm -f "$z"
    ditto -c -k --sequesterRsrc --keepParent "$dest" "$z"
    printf '%-28s %10s bytes\n' 'zip' "$(stat -f %z "$z")"
    echo "-> $z"
fi

if [ "$dmg" = 1 ]; then
    args=(--app "$dest" --out "$root/out/$app_full-macos.dmg")
    [ -z "$sign" ] || args+=(--sign "$sign")
    [ -z "$notarize" ] || args+=(--notarize "$notarize")
    bash "$root/tools/macos/make-dmg.sh" "${args[@]}"
fi

if [ "$run" = 1 ]; then
    exec "$exe"
fi
