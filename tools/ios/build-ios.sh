#!/usr/bin/env bash
# Builds a DIL app as an iPhone and iPad application (what `build.sh --platform ios` runs).
#
#   tools/ios/build-ios.sh --project DIR [--variant V] [--clean] [--sdk simulator|device] [--arch ARCHS]
#                          [--sign IDENTITY] [--profile FILE.mobileprovision] [--share-profile FILE] [--no-ipa]
#                          [--run [--sim NAME|UDID]] [--install --device NAME|UDID]
#                          [--store [--icon FILE.png] [--no-encryption|--encryption]
#                                   [--validate|--upload --api-key ID --api-issuer UUID]]
#
# Output: out/<app>-ios-sim/<App>.app (simulator: x86_64 + arm64, ad-hoc signed) or
#         out/<app>-ios-device/<App>.app and out/<app>.ipa (device: arm64, signed with --sign and --profile).
#         With --store (a device build, --sign a distribution identity, --profile an App Store profile):
#         out/<app>-store.ipa, what the App Store and TestFlight take (tools/ios/store-ios.sh).
# No Xcode project: CMake with Ninja assembles the bundle, and Xcode's own tools finish it -- codesign here,
# simctl and devicectl to run it.
#
# --run     boots a simulator (iPhone 17 Pro unless --sim says), installs the .app, launches it and streams its log
# --install installs the signed .app on a device (xcrun devicectl) and launches it
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"

# The tree these scripts are (a repo clone or an install): an app's CMakeLists.txt takes
# dil-use.cmake from it (apps outside this repository), so it builds against this tree's dil/.
export DIL_ROOT="$root"
. "$root/tools/dil-root.sh"   # clear_moved_dil_build

project='' variant='' clean=0 sdk=simulator archs='' sign='' profile='' share_profile='' ipa=1 run=0 sim='iPhone 17 Pro' install=0 device='' extra=()
store=0 store_args=()
while [ $# -gt 0 ]; do
    case "$1" in
        --project) project="$2"; shift 2 ;;
        --variant) variant="$2"; shift 2 ;;
        --clean) clean=1; shift ;;
        --sdk) sdk="$2"; shift 2 ;;
        --arch) archs="$2"; shift 2 ;;
        --sign) sign="$2"; shift 2 ;;
        --profile) profile="$2"; shift 2 ;;
        --share-profile) share_profile="$2"; shift 2 ;;
        --no-ipa) ipa=0; shift ;;
        --run) run=1; shift ;;
        --sim) sim="$2"; shift 2 ;;
        --install) install=1; shift ;;
        --device) device="$2"; shift 2 ;;
        --store) store=1; shift ;;
        --no-encryption|--encryption|--validate|--upload) store_args+=("$1"); shift ;;
        --icon|--api-key|--api-issuer) store_args+=("$1" "$2"); shift 2 ;;
        *) extra+=("$1"); shift ;;
    esac
done
die() { echo "build-ios: $*" >&2; exit 1; }
if [ "$store" = 1 ]; then
    [ "$sdk" = device ] || die "--store is a device build (--sdk device)"
    [ -n "$sign" ] && [ -n "$profile" ] || die "--store needs --sign (\"Apple Distribution: ...\") and --profile (an App Store profile)"
    [ "$run" = 0 ] && [ "$install" = 0 ] || die "a --store build does not install: the store's signature runs only from TestFlight or the store"
else
    [ ${#store_args[@]} -eq 0 ] || die "${store_args[0]} is for --store"
fi
[ -d "$project" ] || die "no app project at '$project'"
case "$sdk" in simulator|device) ;; *) die "--sdk is simulator or device" ;; esac
case "$archs" in
    '') [ "$sdk" = device ] && archs="arm64" || archs="x86_64;arm64" ;;
    universal) archs="x86_64;arm64" ;;
    arm64|x86_64) ;;
    *) die "--arch is arm64, x86_64 or universal" ;;
esac
[ "$sdk" = simulator ] || [ "$archs" = arm64 ] || die "a device build is arm64"
if [ "$sdk" = device ]; then
    [ -z "$sign" ] || [ -n "$profile" ] || die "--sign needs --profile (a development provisioning profile)"
fi

# An app is named after its folder, unless its CMakeLists.txt says otherwise
# with set(DIL_APP_NAME <name>) -- for a project whose folder has a generic name
# (an app's android and server folders).
dil_app_name() {
    _n="$(sed -nE 's/^[[:space:]]*set\([[:space:]]*DIL_APP_NAME[[:space:]]+"?([A-Za-z0-9_.-]+)"?[[:space:]]*\).*/\1/p' "$1/CMakeLists.txt" 2>/dev/null | head -n 1)"
    if [ -n "$_n" ]; then echo "$_n"; else basename "$1"; fi
}

app="$(dil_app_name "$project")"
app_full="$app${variant:+-$variant}"
tag=$([ "$sdk" = device ] && echo device || echo sim)
build="$root/build/ios-$tag-$app_full"
out="$root/out/$app_full-ios-$tag"

command -v cmake >/dev/null || die "cmake not found (tools/ios/bootstrap.sh)"
command -v ninja >/dev/null || die "ninja not found (tools/ios/bootstrap.sh)"
xcrun --find clang >/dev/null 2>&1 || die "Xcode or its command-line tools are missing (xcode-select --install)"

[ "$clean" = 0 ] || rm -rf "$build"
clear_moved_dil_build "$build" "$project"
cmake -S "$project" -B "$build" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$root/dil/cmake/ios-clang.cmake" -DDIL_IOS_SDK="$sdk" -DDIL_IOS_ARCHS="$archs" \
    -DDIL_APP_VARIANT="$variant" -DCMAKE_BUILD_TYPE=MinSizeRel ${extra[@]+"${extra[@]}"}
cmake --build "$build"

bundle="$(find "$build" -maxdepth 1 -name '*.app' -type d | head -1)"
[ -n "$bundle" ] || die "the build made no .app"
name="$(basename "$bundle")"
rm -rf "$out"; mkdir -p "$out"
ditto "$bundle" "$out/$name"
dest="$out/$name"
exe="$dest/$(/usr/libexec/PlistBuddy -c 'Print CFBundleExecutable' "$dest/Info.plist")"

# Stripped copies (the build directory keeps the symbols): the executable and what is in Frameworks.
strip -x "$exe"
for f in "$dest"/Frameworks/*.framework/*; do [ -f "$f" ] && [ ! "${f##*.}" = plist ] && strip -x "$f" 2>/dev/null || true; done
cp "$build/gen/PrivacyInfo.xcprivacy" "$dest/PrivacyInfo.xcprivacy" 2>/dev/null || true

# The App Store's build: store-ios.sh finishes the bundle, signs it with the distribution identity and makes
# the .ipa (and uploads it, when asked).
if [ "$store" = 1 ]; then
    args=(--app "$dest" --sign "$sign" --profile "$profile" --out "$root/out/$app_full-store.ipa")
    [ -z "$share_profile" ] || args+=(--share-profile "$share_profile")
    # the picture the build's icons were made from, unless --icon names another
    case " ${store_args[*]-} " in
        *' --icon '*) ;;
        *) [ ! -f "$build/gen/icon-source.txt" ] || args+=(--icon "$(cat "$build/gen/icon-source.txt")") ;;
    esac
    exec bash "$root/tools/ios/store-ios.sh" "${args[@]}" ${store_args[@]+"${store_args[@]}"}
fi

# Signing: everything inside first, then the bundle. The simulator takes ad hoc; a device needs an identity and the
# provisioning profile (embedded), and is signed with the entitlements the profile grants.
#
# SHARE_IN's Share.appex (dil_inbound.cmake) is signed first: on a device with its own profile (--share-profile, for
# <bundle id>.share, granting the app group); without one it is taken out, so the app still installs.
appex="$dest/PlugIns/Share.appex"
if [ -d "$appex" ]; then
    if [ "$sdk" = device ] && [ -n "$sign" ]; then
        if [ -n "$share_profile" ]; then
            cp "$share_profile" "$appex/embedded.mobileprovision"
            security cms -D -i "$share_profile" > "$build/gen/share/profile.plist"
            plutil -extract Entitlements xml1 -o "$build/gen/share/device-entitlements.plist" "$build/gen/share/profile.plist"
            codesign --force --sign "$sign" --entitlements "$build/gen/share/device-entitlements.plist" "$appex"
        else
            echo "build-ios: no --share-profile: the share extension is left out" >&2
            rm -rf "$appex"
        fi
    else
        codesign --force --sign - --entitlements "$build/gen/share/entitlements.plist" "$appex"
    fi
fi
if [ "$sdk" = device ] && [ -n "$sign" ]; then
    cp "$profile" "$dest/embedded.mobileprovision"
    plist="$build/gen/profile.plist"
    security cms -D -i "$profile" > "$plist"
    ent="$build/gen/device-entitlements.plist"
    plutil -extract Entitlements xml1 -o "$ent" "$plist"
    for f in "$dest"/Frameworks/*.framework; do [ -e "$f" ] && codesign --force --sign "$sign" "$f"; done
    codesign --force --sign "$sign" --entitlements "$ent" "$dest"
else
    [ "$sdk" = simulator ] || echo "build-ios: no --sign: the device build is left unsigned (it will not install)" >&2
    for f in "$dest"/Frameworks/*.framework; do [ -e "$f" ] && codesign --force --sign - "$f"; done
    # The simulator honours entitlements in an ad hoc signature: the app group and associated domains.
    codesign --force --sign - --entitlements "$build/gen/entitlements.plist" "$dest"
fi
codesign --verify --deep --strict "$dest" 2>&1 || die "the signature does not verify"

printf '\n%-28s %s\n' 'slices' "$(lipo -archs "$exe")"
printf '%-28s %10s bytes\n' 'executable (stripped)' "$(stat -f %z "$exe")"
printf '%-28s %10s bytes\n' '.app' "$(du -sk "$dest" | awk '{print $1 * 1024}')"
echo "-> $dest"

if [ "$sdk" = device ] && [ -n "$sign" ] && [ "$ipa" = 1 ]; then
    z="$root/out/$app_full.ipa"
    rm -rf "$out/Payload" "$z"; mkdir -p "$out/Payload"
    ditto "$dest" "$out/Payload/$name"
    (cd "$out" && zip -qry "$z" Payload)
    rm -rf "$out/Payload"
    printf '%-28s %10s bytes\n' '.ipa' "$(stat -f %z "$z")"
    echo "-> $z"
fi

bundle_id="$(/usr/libexec/PlistBuddy -c 'Print CFBundleIdentifier' "$dest/Info.plist")"
if [ "$run" = 1 ] && [ "$sdk" = simulator ]; then
    "$root/tools/ios/sim.sh" boot "$sim"
    xcrun simctl install "$sim" "$dest"
    exec xcrun simctl launch --console-pty "$sim" "$bundle_id"
fi
if [ "$install" = 1 ] && [ "$sdk" = device ]; then
    [ -n "$device" ] || die "--install needs --device NAME|UDID (xcrun devicectl list devices)"
    xcrun devicectl device install app --device "$device" "$dest"
    exec xcrun devicectl device process launch --console --device "$device" "$bundle_id"
fi
