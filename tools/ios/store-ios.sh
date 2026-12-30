#!/usr/bin/env bash
# Makes a device build of an iPhone and iPad app into what the App Store and TestFlight take: the icon in
# an asset catalog, the Info.plist keys Xcode would have written, the bundle signed for distribution, in an
# .ipa (what `build.sh --platform ios --sdk device --store` runs after the build).
#
#   tools/ios/store-ios.sh --app out/<app>-ios-device/<App>.app
#       --sign "Apple Distribution: You (TEAMID)" --profile <App>_AppStore.mobileprovision
#       [--icon FILE.png] [--share-profile FILE] [--no-encryption | --encryption] [--out FILE.ipa]
#       [--validate | --upload] [--api-key ID --api-issuer UUID]
#
# --sign             the distribution certificate: "Apple Distribution: ..." (or "iPhone Distribution: ...")
# --profile          the App Store provisioning profile of the app's bundle id. It is embedded and the app is
#                    signed with the entitlements it grants.
# --icon             the app's icon, a square PNG, best 1024 x 1024 and opaque: the store's listing shows it,
#                    and its alpha channel is dropped (the store refuses one). Default: the icon the build
#                    used (the bundle's largest), which is too small to look right at 1024.
# --share-profile    the App Store profile of SHARE_IN's share extension (<bundle id>.share); without it the
#                    extension is left out of the upload
# --no-encryption    writes ITSAppUsesNonExemptEncryption = false into the Info.plist: the app uses no
#                    encryption beyond what the system provides (HTTPS, the Keychain), so App Store Connect
#                    does not ask at each upload. --encryption writes true. Neither: the key is left out.
# --out              the .ipa (default: <the app's folder>/../<app>-store.ipa)
# --validate         asks App Store Connect to check the .ipa, and uploads nothing
# --upload           uploads it to App Store Connect (it then shows under TestFlight). Both need
#                    --api-key and --api-issuer: an App Store Connect API key, whose AuthKey_<ID>.p8 is in
#                    ~/.appstoreconnect/private_keys/ (or ./private_keys/).
#
# The .app it is given is changed in place, so run it on the build's output. Nothing is uploaded without
# --upload. It needs the full Xcode: actool compiles the asset catalog (and is known to hang inside some
# virtual machines, which is why an ordinary build does not use it).
set -euo pipefail
die() { echo "store-ios: $*" >&2; exit 1; }

app='' sign='' profile='' icon='' share_profile='' encryption='' out='' validate=0 upload=0 api_key='' api_issuer=''
while [ $# -gt 0 ]; do
    case "$1" in
        --app|--sign|--profile|--icon|--share-profile|--out|--api-key|--api-issuer) [ $# -ge 2 ] || die "$1 needs a value" ;;
    esac
    case "$1" in
        --app) app="$2"; shift 2 ;;
        --sign) sign="$2"; shift 2 ;;
        --profile) profile="$2"; shift 2 ;;
        --icon) icon="$2"; shift 2 ;;
        --share-profile) share_profile="$2"; shift 2 ;;
        --no-encryption) encryption=NO; shift ;;
        --encryption) encryption=YES; shift ;;
        --out) out="$2"; shift 2 ;;
        --validate) validate=1; shift ;;
        --upload) upload=1; shift ;;
        --api-key) api_key="$2"; shift 2 ;;
        --api-issuer) api_issuer="$2"; shift 2 ;;
        *) die "unknown option $1" ;;
    esac
done
[ "$(uname -s)" = Darwin ] || die "an App Store build is made on a Mac"
[ -d "$app" ] && [ -f "$app/Info.plist" ] || die "--app: no iOS application at '$app'"
[ -n "$sign" ] || die "--sign is needed: the distribution certificate (\"Apple Distribution: You (TEAMID)\"; security find-identity -v lists them)"
[ -n "$profile" ] || die "--profile is needed: the App Store provisioning profile of this bundle id"
[ -f "$profile" ] || die "--profile: no file at '$profile'"
[ -z "$share_profile" ] || [ -f "$share_profile" ] || die "--share-profile: no file at '$share_profile'"
[ -z "$icon" ] || [ -f "$icon" ] || die "--icon: no file at '$icon'"
[ "$validate" = 0 ] || [ "$upload" = 0 ] || die "--validate or --upload, not both"
if [ "$validate" = 1 ] || [ "$upload" = 1 ]; then
    [ -n "$api_key" ] && [ -n "$api_issuer" ] || die "--validate and --upload need --api-key and --api-issuer (an App Store Connect API key)"
fi
xc="$(xcodebuild -version 2>/dev/null)" || die "the full Xcode is needed (xcode-select -s /Applications/Xcode.app): the command-line tools have no actool and no iOS SDK"

pb() { /usr/libexec/PlistBuddy -c "$1" "$2"; }
plist="$app/Info.plist"
info() { plutil -extract "$1" raw -o - "$plist" 2>/dev/null || true; }
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

bundle_id="$(info CFBundleIdentifier)"
exe_name="$(info CFBundleExecutable)"
[ -n "$bundle_id" ] && [ -n "$exe_name" ] || die "$plist names no bundle id or no executable"
exe="$app/$exe_name"
[ -f "$exe" ] || die "no executable at $exe"
[ "$(lipo -archs "$exe" | tr -d ' \n')" = arm64 ] || die "$exe is not an arm64 device build (build with --sdk device)"
for key in CFBundleShortVersionString CFBundleVersion MinimumOSVersion; do
    [ -n "$(info "$key")" ] || die "$plist has no $key, which the store requires"
done
min_os="$(info MinimumOSVersion)"

# --- the Info.plist: what Xcode would have written of the machine that built it ---------------------------
sdk_ver="$(xcrun --sdk iphoneos --show-sdk-version)"
sdk_build="$(xcrun --sdk iphoneos --show-sdk-build-version)"
xc_ver="$(printf '%s\n' "$xc" | sed -n 's/^Xcode //p' | head -1)"
xc_build="$(printf '%s\n' "$xc" | sed -n 's/^Build version //p' | head -1)"
IFS=. read -r xa xb xc3 <<<"$xc_ver"
dt_xcode="$(printf '%02d%d%d' "${xa:-0}" "${xb:-0}" "${xc3:-0}")"   # 16.2 is 1620
built_by() {   # an Info.plist: the app's, an extension's
    plutil -replace DTPlatformName -string iphoneos "$1"
    plutil -replace DTPlatformVersion -string "$sdk_ver" "$1"
    plutil -replace DTPlatformBuild -string "$sdk_build" "$1"
    plutil -replace DTSDKName -string "iphoneos$sdk_ver" "$1"
    plutil -replace DTSDKBuild -string "$sdk_build" "$1"
    plutil -replace DTXcode -string "$dt_xcode" "$1"
    [ -z "$xc_build" ] || plutil -replace DTXcodeBuild -string "$xc_build" "$1"
    plutil -replace DTCompiler -string com.apple.compilers.llvm.clang.1_0 "$1"
    plutil -replace BuildMachineOSBuild -string "$(sw_vers -buildVersion)" "$1"
    plutil -replace CFBundleSupportedPlatforms -json '["iPhoneOS"]' "$1"
}
built_by "$plist"
[ -z "$encryption" ] || plutil -replace ITSAppUsesNonExemptEncryption -bool "$encryption" "$plist"

# --- the icon: an asset catalog, which the store requires -------------------------------------------------
if [ -z "$icon" ]; then
    # the largest the build put in the bundle
    icon="$(find "$app" -maxdepth 1 -name 'AppIcon*.png' -exec stat -f '%z %N' {} + | sort -n | tail -1 | cut -d' ' -f2-)"
    [ -n "$icon" ] || die "the bundle has no icon to start from: give --icon FILE.png (1024 x 1024)"
    echo "store-ios: no --icon: the store's 1024 px icon is made from $(basename "$icon"), enlarged. Give a 1024 px PNG for a sharp one." >&2
fi
catalog="$work/Assets.xcassets"
set_dir="$catalog/AppIcon.appiconset"
mkdir -p "$set_dir"
# 1024 x 1024 and opaque: through a JPEG and back, which is what drops the alpha channel the store refuses.
sips -s format jpeg -s formatOptions 100 -z 1024 1024 "$icon" --out "$work/icon.jpg" >/dev/null
sips -s format png "$work/icon.jpg" --out "$set_dir/icon-1024.png" >/dev/null
printf '%s\n' '{ "info" : { "author" : "xcode", "version" : 1 } }' >"$catalog/Contents.json"
printf '%s\n' '{ "images" : [ { "filename" : "icon-1024.png", "idiom" : "universal", "platform" : "ios", "size" : "1024x1024" } ],' \
    '  "info" : { "author" : "xcode", "version" : 1 } }' >"$set_dir/Contents.json"
# The loose icons the build made go: actool writes the ones the catalog's Info.plist keys name.
find "$app" -maxdepth 1 -name 'AppIcon*.png' -delete
devices=()
family="$(plutil -extract UIDeviceFamily json -o - "$plist" 2>/dev/null || echo '[1,2]')"
case "$family" in *1*) devices+=(--target-device iphone) ;; esac
case "$family" in *2*) devices+=(--target-device ipad) ;; esac
xcrun actool "$catalog" --compile "$app" --platform iphoneos --minimum-deployment-target "$min_os" \
    --app-icon AppIcon --output-partial-info-plist "$work/icons.plist" ${devices[@]+"${devices[@]}"} \
    --output-format human-readable-text >"$work/actool.log" 2>&1 || { cat "$work/actool.log" >&2; die "actool could not compile the icon"; }
[ -f "$app/Assets.car" ] || { cat "$work/actool.log" >&2; die "actool wrote no Assets.car"; }
pb 'Delete :CFBundleIcons' "$plist" >/dev/null 2>&1 || true
pb 'Delete :CFBundleIcons~ipad' "$plist" >/dev/null 2>&1 || true
pb "Merge $work/icons.plist" "$plist" >/dev/null
[ -n "$(plutil -extract CFBundleIcons.CFBundlePrimaryIcon.CFBundleIconName raw -o - "$plist" 2>/dev/null || true)" ] ||
    die "the Info.plist names no icon after actool: see $work/actool.log"

# --- the entitlements a distribution profile grants --------------------------------------------------------
# $1: the profile, $2: the bundle id it must be for, $3: where the entitlements go
profile_entitlements() {
    security cms -D -i "$1" >"$work/p.plist" || die "'$1' is not a provisioning profile"
    plutil -extract Entitlements xml1 -o "$3" "$work/p.plist" || die "'$1' holds no entitlements"
    local team id
    team="$(pb 'Print :com.apple.developer.team-identifier' "$3" 2>/dev/null || true)"
    id="$(pb 'Print :application-identifier' "$3" 2>/dev/null || true)"
    [ -n "$team" ] && [ -n "$id" ] || die "'$1' names no team or no application"
    case "$id" in
        "$team.$2") ;;
        "$team."*'*') pb "Set :application-identifier $team.$2" "$3" ;;   # a wildcard profile: this app's own
        *) die "'$1' is for $id, and the bundle is $team.$2" ;;
    esac
    # A wildcard keychain group is not what an app is signed with either.
    if [ "$(pb 'Print :keychain-access-groups:0' "$3" 2>/dev/null || true)" = "$team.*" ]; then
        pb "Set :keychain-access-groups:0 $team.$2" "$3"
    fi
    [ "$(pb 'Print :get-task-allow' "$3" 2>/dev/null || echo false)" != true ] ||
        die "'$1' is a development profile (get-task-allow): the store takes an App Store profile"
    if pb 'Print :ProvisionedDevices' "$work/p.plist" >/dev/null 2>&1; then
        echo "store-ios: warning: '$1' lists devices: it is an Ad Hoc profile. The .ipa installs on those devices; the store will refuse it." >&2
    fi
}

# --- the signature: everything inside first, then the bundle ------------------------------------------------
xattr -cr "$app"
rm -rf "$app/_CodeSignature" "$app/embedded.mobileprovision"
appex="$app/PlugIns/Share.appex"
if [ -d "$appex" ]; then
    if [ -n "$share_profile" ]; then
        share_id="$(plutil -extract CFBundleIdentifier raw -o - "$appex/Info.plist")"
        built_by "$appex/Info.plist"
        profile_entitlements "$share_profile" "$share_id" "$work/share-ent.plist"
        cp "$share_profile" "$appex/embedded.mobileprovision"
        codesign --force --sign "$sign" --entitlements "$work/share-ent.plist" "$appex"
    else
        echo "store-ios: no --share-profile: the share extension is left out" >&2
        rm -rf "$appex"
        rmdir "$app/PlugIns" 2>/dev/null || true
    fi
fi
profile_entitlements "$profile" "$bundle_id" "$work/ent.plist"
cp "$profile" "$app/embedded.mobileprovision"
for f in "$app"/Frameworks/*.framework "$app"/Frameworks/*.dylib; do
    [ -e "$f" ] && codesign --force --sign "$sign" "$f"
done
codesign --force --sign "$sign" --entitlements "$work/ent.plist" "$app"
codesign --verify --deep --strict "$app" || die "the signature does not verify"

# --- the .ipa --------------------------------------------------------------------------------------------
if [ -z "$out" ]; then
    folder="$(cd "$(dirname "$app")" && pwd)"
    base="$(basename "$folder")"
    out="$(dirname "$folder")/${base%-ios-device}-store.ipa"
fi
mkdir -p "$work/ipa/Payload"
ditto "$app" "$work/ipa/Payload/$(basename "$app")"
rm -f "$out"
(cd "$work/ipa" && zip -qry "$work/app.ipa" Payload)
mv "$work/app.ipa" "$out"

printf '%-28s %s\n' 'bundle id' "$bundle_id"
printf '%-28s %s (%s)\n' 'version' "$(info CFBundleShortVersionString)" "$(info CFBundleVersion)"
printf '%-28s %10s bytes\n' '.ipa' "$(stat -f %z "$out")"
echo "-> $out"

# --- App Store Connect -----------------------------------------------------------------------------------
if [ "$validate" = 1 ]; then
    xcrun altool --validate-app -f "$out" -t ios --apiKey "$api_key" --apiIssuer "$api_issuer"
elif [ "$upload" = 1 ]; then
    xcrun altool --upload-app -f "$out" -t ios --apiKey "$api_key" --apiIssuer "$api_issuer"
    echo "uploaded: it shows in App Store Connect, under TestFlight, once Apple has processed it"
fi
