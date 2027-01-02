#!/usr/bin/env bash
# Builds a DIL app for Android (an APK, without Gradle), Linux (an AppImage), macOS (an .app) or iOS and iPadOS
# (an .app for the simulator, a signed .ipa for a device).
# The POSIX counterpart of build.ps1, which stays the Windows path.
#
#   ./build.sh [options] [app]
#
# app (or --project DIR) is the app's folder, relative to the current folder or full: samples/demo,
# ../myapp. Nothing is looked up by name, and there is no default.
#
#   --platform android|linux|macos|ios   what to build for (default android)
#   --project DIR              the app (or as the one argument that is not an option)
#   --variant NAME             AndroidManifest.<variant>.xml / LinuxManifest.<variant>.json / MacManifest...
#                              (none of its own: the plain one, id/package and name suffixed with the variant)
#   --variant all              every variant set(DIL_APP_VARIANTS ...) in the app's CMakeLists.txt lists
#   --abi arm64-v8a|armeabi-v7a|x86_64   Android ABI (default: the app's AndroidManifest.json "abis", else
#                              arm64-v8a). Given, it replaces the manifest's list.
#   --arch x86_64|aarch64      Linux architecture (default: this machine's)
#   --min-sdk N                Android minSdk (default 24)
#   --target-sdk N             Android targetSdkVersion and the android.jar compiled against (default: the project's
#                              dil_app(... TARGET_SDK n), else the newest platform installed)
#   --stl none|system|c++_static
#   --clean                    delete the build directory first
#   --install                  adb install and start the app (Android)
#   --aab                      Android: also out/<app>.aab and the native debug symbols zip (BUNDLETOOL_JAR, a JDK)
#   --armv7                    Android: an armeabi-v7a lane beside the others, in the APK and the bundle
#                              (an app that always ships it says so itself: AndroidManifest.json,
#                              "abis": ["arm64-v8a", "armeabi-v7a"])
#   --serial ID                adb device (default $ANDROID_SERIAL)
#   --debug                    Android: a debuggable build: -O0 -g, dilc --debug-lines,
#                              android:debuggable; out/<app>-debug.apk, symbols in out/<app>-debug-symbols/
#   --no-appimage              Linux: stop at out/<app>-linux-<arch>/
#   --run                      Linux, macOS: start the result
#   --no-zip                   macOS: stop at out/<app>-macos/<App>.app
#   --sign ID / --notarize P   macOS: Developer ID signing and notarization (default: ad hoc)
#   --dmg                      macOS: also out/<app>-macos.dmg, signed and notarized as the app is
#   --store                    macOS, iOS: the App Store's build instead. --sign is then the distribution
#                              identity ("Apple Distribution: ...") and --profile the store's provisioning
#                              profile; macOS also takes --installer-sign ID ("3rd Party Mac Developer
#                              Installer: ...") and --sandbox LIST. Out: out/<app>-macos-store.pkg,
#                              out/<app>-store.ipa. docs/RELEASE.md has the whole path.
#   --no-encryption            --store: the app uses no encryption of its own (ITSAppUsesNonExemptEncryption)
#   --icon FILE.png            --store, iOS: the 1024 px icon of the store's listing
#   --validate / --upload      --store: have App Store Connect check the result, or upload it; with
#                              --api-key ID --api-issuer UUID (an App Store Connect API key)
#   --mac-arch universal|arm64|x86_64   macOS slices (default universal)
#   --sdk simulator|device     iOS: the simulator (x86_64 + arm64, ad hoc signed) or a device (arm64) (default simulator)
#   --ios-arch ARCHS           iOS: arm64, x86_64 or universal
#   --profile FILE             iOS device: the development provisioning profile (with --sign: a signing identity);
#                              with --store, macOS too: the App Store profile
#   --sim NAME                 iOS: the simulator --run uses (default "iPhone 17 Pro")
#   --device NAME|UDID         iOS: the device --install uses
#   --dil-root DIR             the DIL checkout that builds the app, when it is not this one: its own build.sh
#                              takes the build over. Without it: DIL_ROOT, the app's dil-root.txt, else this
#                              checkout (BUILD.md, "Which DIL builds an app").
#   --local-dil                build against this working tree's dil/ instead of the version the app's
#                              Manifest.json names (-DDIL_LOCAL=ON; DIL_LOCAL=1 in the environment does the
#                              same). Without it each configure passes -DDIL_LOCAL=OFF, so the build dir
#                              goes back to the manifest's version.
#   --tools                    build dilc only (into build/dilc/bin/dilc) and stop
#   -h, --help
#
# Environment: ANDROID_NDK_HOME, ANDROID_HOME / ANDROID_SDK_ROOT, JAVA_HOME; BUNDLETOOL_JAR for --aab;
# DIL_KEYSTORE, DIL_KEY_ALIAS, DIL_STORE_PASS, DIL_KEY_PASS to sign with a release key instead of keys/debug.keystore.
# tools/linux/bootstrap.sh (tools/macos/bootstrap.sh on a Mac) says what is missing.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# what the caller said, before this script sets them (for "Which DIL builds an app", below)
args_given=("$@") dil_root_env="${DIL_ROOT:-}" dil_root_ours="${DIL_ROOT_SET_BY_SCRIPT:-}" dil_root_arg=''

# The tree these scripts are (a repo clone or an install): an app's CMakeLists.txt takes
# dil-use.cmake from it (apps outside this repository), so it builds against this tree's dil/.
# DIL_ROOT_SET_BY_SCRIPT says it was set here, not by the user.
export DIL_ROOT="$root" DIL_ROOT_SET_BY_SCRIPT="$root"

platform=android abi=arm64-v8a abi_given=0 aab=0 armv7=0 arch="$(uname -m)" min_sdk=24 target_sdk_asked=0 stl=c++_static
clean=0 install=0 serial="${ANDROID_SERIAL:-}" project='' variant=''
appimage=1 run=0 tools_only=0 debug=0 app_arg='' extra=() zip=1 sign='' notarize='' mac_arch=universal
ios_sdk=simulator ios_arch='' profile='' sim='iPhone 17 Pro' device= local_dil=0
dmg=0 store=0 installer_sign='' sandbox='' store_icon='' store_args=()

usage() { sed -n '2,/^set -e/p' "${BASH_SOURCE[0]}" | sed '$d' | sed 's/^# \{0,1\}//'; }
die() { echo "build.sh: $*" >&2; exit 1; }

orig_args=("$@")
while [ $# -gt 0 ]; do
    case "$1" in
        --platform|--project|--variant|--abi|--arch|--min-sdk|--target-sdk|--stl|--serial|--sign|--notarize|--mac-arch|\
        --sdk|--ios-arch|--profile|--sim|--device|--dil-root|--installer-sign|--sandbox|--icon|--api-key|--api-issuer)
            [ $# -ge 2 ] || die "$1 needs a value (see --help)" ;;
    esac
    case "$1" in
        --platform) platform="$2"; shift 2 ;;
        --project)  project="$2"; shift 2 ;;
        --variant)  variant="$2"; shift 2 ;;
        --abi)      abi="$2" abi_given=1; shift 2 ;;
        --arch)     arch="$2"; shift 2 ;;
        --min-sdk)  min_sdk="$2"; shift 2 ;;
        --target-sdk) target_sdk_asked="$2"; shift 2 ;;
        --stl)      stl="$2"; shift 2 ;;
        --serial)   serial="$2"; shift 2 ;;
        --clean)    clean=1; shift ;;
        --install)  install=1; shift ;;
        --aab)      aab=1; shift ;;
        --armv7)    armv7=1; shift ;;
        --debug)    debug=1; shift ;;
        --no-appimage) appimage=0; shift ;;
        --run)      run=1; shift ;;
        --no-zip)   zip=0; shift ;;
        --sign)     sign="$2"; shift 2 ;;
        --notarize) notarize="$2"; shift 2 ;;
        --mac-arch) mac_arch="$2"; shift 2 ;;
        --sdk)      ios_sdk="$2"; shift 2 ;;
        --ios-arch) ios_arch="$2"; shift 2 ;;
        --profile)  profile="$2"; shift 2 ;;
        --sim)      sim="$2"; shift 2 ;;
        --device)   device="$2"; shift 2 ;;
        --dmg)      dmg=1; shift ;;
        --store)    store=1; shift ;;
        --installer-sign) installer_sign="$2"; shift 2 ;;
        --no-encryption|--encryption|--validate|--upload) store_args+=("$1"); shift ;;
        --sandbox)  sandbox="$2"; shift 2 ;;
        --icon)     store_icon="$2"; shift 2 ;;
        --api-key|--api-issuer) store_args+=("$1" "$2"); shift 2 ;;
        --tools)    tools_only=1; shift ;;
        --local-dil) local_dil=1; shift ;;
        --dil-root) dil_root_arg="$2"; shift 2 ;;
        --dil-root=*) dil_root_arg="${1#--dil-root=}"; shift ;;
        -h|--help)  usage; exit 0 ;;
        --) shift; extra+=("$@"); break ;;
        -*) die "unknown option $1 (see --help)" ;;
        *)  [ -z "$app_arg" ] || die "one app only"; app_arg="$1"; shift ;;
    esac
done

# Which DIL checkout builds the app (BUILD.md, "Which DIL builds an app"): --dil-root, DIL_ROOT,
# the app's dil-root.txt, else this one. Another checkout's own build.sh takes the build over, so
# its scripts and its dil/ go together.
. "$root/tools/dil-root.sh"
dil_root_found="$(resolve_dil_root "$dil_root_arg" "${project:-$app_arg}" "$root" "$dil_root_env" "$dil_root_ours")" || exit 1
if [ "$dil_root_found" != "$root" ]; then
    echo "dil         $dil_root_found (its build.sh builds this)"
    rest=()
    while IFS= read -r -d '' a; do rest+=("$a"); done < <(without_dil_root ${args_given[@]+"${args_given[@]}"})
    DIL_ROOT="$dil_root_found" DIL_ROOT_SET_BY_SCRIPT='' exec "$dil_root_found/build.sh" ${rest[@]+"${rest[@]}"}
fi

case "$platform" in android|linux|macos|ios) ;; *) die "--platform is android, linux, macos or ios" ;; esac
# Options of another platform's do nothing here: said, rather than left to be wondered about.
for a in ${orig_args[@]+"${orig_args[@]}"}; do
    case "$a" in
        --) break ;;
        --abi|--min-sdk|--target-sdk|--stl|--aab|--armv7|--serial) for_='android' ;;
        --install) for_='android ios' ;;
        --arch|--no-appimage) for_='linux' ;;
        --run) for_='linux macos ios' ;;
        --no-zip|--notarize|--mac-arch|--dmg|--installer-sign|--sandbox) for_='macos' ;;
        --sign|--store|--profile|--no-encryption|--encryption|--validate|--upload|--api-key|--api-issuer) for_='macos ios' ;;
        --sdk|--ios-arch|--sim|--device|--icon) for_='ios' ;;
        *) continue ;;
    esac
    case " $for_ " in *" $platform "*) ;; *) echo "warning: $a does nothing for --platform $platform (it is for: $for_)" >&2 ;; esac
done
case "$abi" in arm64-v8a|armeabi-v7a|x86_64) ;; *) die "--abi: arm64-v8a, armeabi-v7a or x86_64" ;; esac
case "$arch" in arm64) arch=aarch64 ;; amd64) arch=x86_64 ;; esac
dil_local_def=-DDIL_LOCAL=$([ "$local_dil" = 1 ] && echo ON || echo OFF)
[ "$local_dil" = 0 ] || echo "dil         this working tree (--local-dil)"
[ "$debug" = 0 ] || [ "$platform" != ios ] || die "--debug builds Android, Linux or macOS; a Windows debug build is build.ps1 -Debug -Platform windows"

# --- host tools --------------------------------------------------------------
pick_cmake() {
    if command -v cmake >/dev/null; then command -v cmake; return; fi
    local c; c="$(ls -d "$sdk"/cmake/*/bin/cmake 2>/dev/null | sort -V | tail -1 || true)"
    [ -n "$c" ] || die "cmake not found (tools/linux/bootstrap.sh)"; echo "$c"
}
pick_ninja() {
    if command -v ninja >/dev/null; then command -v ninja; return; fi
    local c; c="$(ls -d "$sdk"/cmake/*/bin/ninja 2>/dev/null | sort -V | tail -1 || true)"
    [ -n "$c" ] || die "ninja not found (tools/linux/bootstrap.sh)"; echo "$c"
}

sdk="${ANDROID_SDK_ROOT:-${ANDROID_HOME:-}}"
[ -n "$sdk" ] || for d in "$HOME/Android/Sdk" "$HOME/Library/Android/sdk"; do [ -d "$d" ] && sdk="$d" && break; done

if [ "$tools_only" = 1 ]; then
    cmake="$(pick_cmake)"; ninja="$(pick_ninja)"
    mkdir -p "$root/build/dilc"
    "$cmake" -S "$root/dil/compiler" -B "$root/build/dilc/build" -G Ninja \
        -DCMAKE_MAKE_PROGRAM="$ninja" -DCMAKE_BUILD_TYPE=Release -DDILC_OUTPUT_DIR="$root/build/dilc/bin"
    "$cmake" --build "$root/build/dilc/build"
    echo "-> $root/build/dilc/bin/dilc"
    exit 0
fi

# An app is named after its folder, unless its CMakeLists.txt says otherwise
# with set(DIL_APP_NAME <name>) -- for a project whose folder has a generic name
# (an app's android and server folders).
dil_app_name() {
    _n="$(sed -nE 's/^[[:space:]]*set\([[:space:]]*DIL_APP_NAME[[:space:]]+"?([A-Za-z0-9_.-]+)"?[[:space:]]*\).*/\1/p' "$1/CMakeLists.txt" 2>/dev/null | head -n 1)"
    if [ -n "$_n" ]; then echo "$_n"; else basename "$1"; fi
}

# --- which app ---------------------------------------------------------------
# its folder, relative to the current folder or full; nothing is looked up by name
if [ -n "$app_arg" ]; then
    [ -z "$project" ] || die "name the app once"
    project="$app_arg"
fi
[ -n "$project" ] || die "name the app: its folder, relative to the current folder or full (samples/demo, ../myapp)"
[ -f "$project/CMakeLists.txt" ] || die "\"$project\" is not an app folder (no CMakeLists.txt there)"
project="$(cd "$project" && pwd)"
app="$(dil_app_name "$project")"
# --variant all: each listed variant in turn (tools/variants.py), then a table.
if [ "$variant" = all ]; then
    variants="$(python3 "$root/tools/variants.py" "$project" "$root")" || exit 1
    echo "variants    $(echo $variants | sed 's/ /, /g')"
    echo
    rest=() skip=0
    for a in ${orig_args[@]+"${orig_args[@]}"}; do
        if [ "$skip" = 1 ]; then skip=0; continue; fi
        if [ "$a" = --variant ]; then skip=1; continue; fi
        rest+=("$a")
    done
    report='' failed=0
    for v in $variants; do
        echo "=== $app --variant $v ==="
        if "${BASH_SOURCE[0]}" ${rest[@]+"${rest[@]}"} --variant "$v"; then
            report+="$v"$'\t'"ok"$'\n'
        else
            report+="$v"$'\t'"FAILED"$'\n'; failed=1
        fi
        echo
    done
    printf 'Variant\tResult\n%s' "$report" | column -t -s $'\t' 2>/dev/null || printf '%s' "$report"
    exit $failed
fi

app_full="$app${variant:+-$variant}"

if [ "$platform" = linux ]; then
    args=(--project "$project" --arch "$arch")
    [ -z "$variant" ] || args+=(--variant "$variant")
    [ "$clean" = 0 ] || args+=(--clean)
    [ "$appimage" = 1 ] || args+=(--no-appimage)
    [ "$run" = 0 ] || args+=(--run)
    [ "$debug" = 0 ] || args+=(--debug)
    args+=("$dil_local_def")
    exec "$root/tools/linux/build-linux.sh" "${args[@]}" ${extra[@]+"${extra[@]}"}
fi

if [ "$platform" = macos ]; then
    [ "$(uname -s)" = Darwin ] || die "--platform macos builds on a Mac"
    args=(--project "$project" --arch "$mac_arch")
    [ -z "$variant" ] || args+=(--variant "$variant")
    [ "$clean" = 0 ] || args+=(--clean)
    [ "$zip" = 1 ] || args+=(--no-zip)
    [ "$run" = 0 ] || args+=(--run)
    [ -z "$sign" ] || args+=(--sign "$sign")
    [ -z "$notarize" ] || args+=(--notarize "$notarize")
    [ "$debug" = 0 ] || args+=(--debug)
    [ "$dmg" = 0 ] || args+=(--dmg)
    [ "$store" = 0 ] || args+=(--store)
    [ -z "$installer_sign" ] || args+=(--installer-sign "$installer_sign")
    [ -z "$profile" ] || args+=(--profile "$profile")
    [ -z "$sandbox" ] || args+=(--sandbox "$sandbox")
    args+=(${store_args[@]+"${store_args[@]}"})
    args+=("$dil_local_def")
    exec "$root/tools/macos/build-macos.sh" "${args[@]}" ${extra[@]+"${extra[@]}"}
fi

if [ "$platform" = ios ]; then
    [ "$(uname -s)" = Darwin ] || die "--platform ios builds on a Mac"
    args=(--project "$project" --sdk "$ios_sdk")
    [ -z "$ios_arch" ] || args+=(--arch "$ios_arch")
    [ -z "$variant" ] || args+=(--variant "$variant")
    [ "$clean" = 0 ] || args+=(--clean)
    [ -z "$sign" ] || args+=(--sign "$sign")
    [ -z "$profile" ] || args+=(--profile "$profile")
    [ "$run" = 0 ] || args+=(--run --sim "$sim")
    [ "$install" = 0 ] || args+=(--install --device "$device")
    [ "$store" = 0 ] || args+=(--store)
    [ -z "$store_icon" ] || args+=(--icon "$store_icon")
    args+=(${store_args[@]+"${store_args[@]}"})
    args+=("$dil_local_def")
    exec "$root/tools/ios/build-ios.sh" "${args[@]}" ${extra[@]+"${extra[@]}"}
fi

# --- Android -----------------------------------------------------------------
# The signing key, before anything is compiled. keys/ is not in the repository (.gitignore):
# each machine has its own copy. A build that made a new key whenever the file was missing
# would sign with another key than the one the apps on your phone were installed with, and
# Android refuses such an update. DIL_KEYSTORE (a release key) and DIL_MAKE_DEBUG_KEY=1 (make
# a new debug key, as a clean CI machine wants) both pass.
if [ -z "${DIL_KEYSTORE:-}" ] && [ ! -f "$root/keys/debug.keystore" ] && [ "${DIL_MAKE_DEBUG_KEY:-}" != 1 ]; then
    cat >&2 <<KEYS
build.sh: no signing key: $root/keys/debug.keystore is missing.

Android builds sign the APK with a keystore that is kept out of the repository. Put this
file in place:

    $root/keys/debug.keystore
        a Java keystore (JKS or PKCS12) holding one key:
        alias "androiddebugkey", store password "android", key password "android"

Use the copy you already sign with if you have one (apps installed with another key cannot
be updated by this build). To make a new one:

    keytool -genkeypair -keystore "$root/keys/debug.keystore" -storepass android -keypass android -alias androiddebugkey -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=Android Debug,O=Android,C=US"

or set DIL_MAKE_DEBUG_KEY=1 and the build makes it. To sign with a release key instead, set
DIL_KEYSTORE, DIL_KEY_ALIAS, DIL_STORE_PASS (and DIL_KEY_PASS).
KEYS
    exit 1
fi
if [ -n "${DIL_KEYSTORE:-}" ]; then
    [ -f "$DIL_KEYSTORE" ] || die "DIL_KEYSTORE names no file: $DIL_KEYSTORE"
    [ -n "${DIL_KEY_ALIAS:-}" ] && [ -n "${DIL_STORE_PASS:-}" ] || die "DIL_KEYSTORE needs DIL_KEY_ALIAS and DIL_STORE_PASS"
fi

case "$(uname -s)" in Darwin) deps=./install-deps-macos.sh ;; *) deps=./install-deps-linux.sh ;; esac
[ -d "$sdk" ] || die "Android SDK not found. Set ANDROID_HOME, or run $deps to install it."

# the highest version under a folder; nothing (and no failure, under pipefail) when there is none
newest() { { ls -d "$1"/*/ 2>/dev/null || true; } | sed 's:/$::' | sort -V | tail -1; }
size_of() { wc -c < "$1" | tr -d ' '; }   # (stat's options differ between Linux and macOS)

# The NDK: ANDROID_NDK_HOME, else the newest in the SDK (what build.ps1 uses, so both hosts build with the
# same one), else a standalone unpack in ~ (android-ndk-r27d-linux/android-ndk-r27d).
ndk="${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-}}"
[ -n "$ndk" ] || ndk="$(newest "$sdk/ndk" 2>/dev/null || true)"
if [ -z "$ndk" ] || [ ! -f "$ndk/build/cmake/android.toolchain.cmake" ]; then
    ndk=""
    for d in "$HOME"/android-ndk-*/android-ndk-* "$HOME"/android-ndk-*; do
        [ -f "$d/build/cmake/android.toolchain.cmake" ] && ndk="$d" && break
    done
fi
[ -f "$ndk/build/cmake/android.toolchain.cmake" ] || die "Android NDK not found. Set ANDROID_NDK_HOME, or run $deps to install it."
build_tools="$(newest "$sdk/build-tools")"
[ -n "$build_tools" ] || die "no build-tools under $sdk/build-tools: run $deps, or sdkmanager \"build-tools;35.0.0\""
# The highest numbered platform; a preview ("android-Baklava") or a minor release ("android-36.1") is skipped, as
# build.ps1 does.
platform_dir='' target_sdk=0
for d in "$sdk"/platforms/android-*/; do
    n="${d%/}"; n="${n##*/android-}"
    case "$n" in ''|*[!0-9]*) continue ;; esac
    [ "$n" -le "$target_sdk" ] || { target_sdk="$n"; platform_dir="${d%/}"; }
done
[ -n "$platform_dir" ] || die "no numbered android-<n> platform under $sdk/platforms: run $deps, or sdkmanager \"platforms;android-35\""
android_jar="$platform_dir/android.jar"
newest_sdk="$target_sdk" newest_jar="$android_jar"
# A pinned target (--target-sdk, or the project's dil_app(... TARGET_SDK n) once CMake has configured): aapt2
# links against that platform's jar when it is installed, else against the newest one, which still knows every
# attribute the pinned level does. Older than minSdk is refused.
set_target_sdk() {
    local level="$1" from="$2"
    [ "$level" -ge "$min_sdk" ] || die "$from asks for target SDK $level, below minSdk $min_sdk"
    [ "$level" -le "$newest_sdk" ] || die "$from asks for target SDK $level; the newest platform installed is android-$newest_sdk (sdkmanager \"platforms;android-$level\")"
    target_sdk="$level"
    android_jar="$sdk/platforms/android-$level/android.jar"
    [ -f "$android_jar" ] || android_jar="$newest_jar"
}
[ "$target_sdk_asked" -le 0 ] || set_target_sdk "$target_sdk_asked" --target-sdk
case "$(uname -s)" in Darwin) tag=darwin-x86_64 ;; *) tag=linux-x86_64 ;; esac
strip="$ndk/toolchains/llvm/prebuilt/$tag/bin/llvm-strip"
aapt2="$build_tools/aapt2" zipalign="$build_tools/zipalign" apksigner="$build_tools/apksigner" d8="$build_tools/d8"
cmake="$(pick_cmake)"; ninja="$(pick_ninja)"
for t in "$cmake" "$ninja" "$aapt2" "$zipalign" "$apksigner" "$strip" "$android_jar"; do
    [ -e "$t" ] || die "missing tool: $t (run $deps to install what is missing)"
done

# javac for DIL's input method bridge; without one the app still builds.
javac=''
for c in "${JAVA_HOME:+$JAVA_HOME/bin/javac}" "$(command -v javac 2>/dev/null || true)" \
         /opt/homebrew/opt/openjdk@17/bin/javac /usr/local/opt/openjdk@17/bin/javac \
         "$HOME"/OpenJDK*/*/bin/javac /usr/lib/jvm/*/bin/javac; do
    # An asdf/jenv shim can exist and still not run: ask it.
    if [ -n "$c" ] && [ -x "$c" ] && "$c" -version >/dev/null 2>&1; then javac="$c"; break; fi
done
# Put the JDK we verified first on PATH: apksigner, d8 and keytool find `java` there.
if [ -n "$javac" ]; then
    # (python's realpath: macOS before 12.3 has no readlink -f)
    javac="$(python3 -c 'import os, sys; print(os.path.realpath(sys.argv[1]))' "$javac")"
    export JAVA_HOME="$(dirname "$(dirname "$javac")")"
    export PATH="$JAVA_HOME/bin:$PATH"
fi
ime=()
[ -z "$javac" ] || [ ! -x "$d8" ] || ime=("-DDIL_JAVAC=$javac" "-DDIL_D8=$d8" "-DDIL_ANDROID_JAR=$android_jar")

# What --aab and --install need, before anything is compiled.
if [ "$aab" = 1 ]; then
    [ -n "${BUNDLETOOL_JAR:-}" ] && [ -f "$BUNDLETOOL_JAR" ] || die "--aab needs bundletool: download bundletool-all-<version>.jar from https://github.com/google/bundletool/releases and set BUNDLETOOL_JAR"
    command -v jarsigner >/dev/null || [ -z "${JAVA_HOME:-}" ] || export PATH="$JAVA_HOME/bin:$PATH"
    command -v java >/dev/null && command -v jarsigner >/dev/null || die "--aab needs a JDK (java, jarsigner): set JAVA_HOME"
fi
if [ "$install" = 1 ]; then
    adb="$sdk/platform-tools/adb"; [ -x "$adb" ] || adb="$(command -v adb)" || die "adb not found (run $deps, or sdkmanager platform-tools)"
    target=(); [ -z "$serial" ] || target=(-s "$serial")
    if [ -z "$serial" ]; then
        n="$("$adb" devices | tail -n +2 | grep -c $'\tdevice' || true)"
        [ "$n" -gt 0 ] || die "no device or emulator attached"
        if [ "$n" -gt 1 ]; then "$adb" devices | tail -n +2 | grep $'\tdevice' | sed 's/^/  /'; die "more than one device attached: pass --serial"; fi
    fi
fi

# A variant with no AndroidManifest.<variant>.xml of its own builds from the plain one: aapt2 renames the
# package to <package>.<variant> and a literal label gets " (<variant>)" (dil/cmake/dil_variants.cmake).
manifest_leaf="AndroidManifest${variant:+.$variant}.xml" variant_fallback=0
if [ -n "$variant" ] && [ ! -f "$project/$manifest_leaf" ]; then manifest_leaf=AndroidManifest.xml variant_fallback=1; fi
for n in CMakeLists.txt "$manifest_leaf"; do
    [ -f "$project/$n" ] || die "$project is not a DIL app project: it has no $n"
done
manifest="$project/$manifest_leaf"
{ IFS=$'\t' read -r package label; IFS= read -r has_code_attr; IFS= read -r activity; } < <(python3 "$root/tools/linux/manifest_info.py" "$manifest")
[ -n "$package" ] || die "$manifest declares no package"
# AndroidManifest[.<variant>].json, Android's optional platform manifest: its keys over Manifest.json's (the
# central manifest every platform reads first; dil/cmake/dil_manifest.cmake), and "abis", the ABIs this app
# ships.
{ IFS= read -r central_name; IFS= read -r manifest_abis; } < <(python3 "$root/tools/linux/android_manifest.py" "$project" "$variant") \
    || die "could not read $project's Manifest.json / AndroidManifest.json"
# The label: the manifest's android:label, else the name those two give, written into the copy aapt2
# links -- else the folder name.
label_from_central=0
if [ -z "$label" ] && [ -n "$central_name" ]; then label="$central_name" label_from_central=1; fi
# The lanes: --abi's, else the manifest's "abis", else arm64-v8a; --armv7 adds armeabi-v7a to any of them.
# The first is the main lane: the build directory, the assets and the dex are its.
abis=("$abi")
if [ -n "$manifest_abis" ]; then
    if [ "$abi_given" = 1 ]; then
        echo "note: --abi $abi replaces AndroidManifest.json's abis ($manifest_abis)"
    else
        read -r -a abis <<<"$manifest_abis"
        abi="${abis[0]}"
    fi
fi
case " ${abis[*]} " in *" armeabi-v7a "*) ;; *) [ "$armv7" = 0 ] || abis+=(armeabi-v7a) ;; esac
[ -n "$label" ] || label="$app_full"
rename_args=()
if [ "$variant_fallback" = 1 ]; then
    segment="$(printf '%s' "$variant" | sed 's/[^A-Za-z0-9_]/_/g; s/^\([0-9]\)/v\1/')"
    package="$package.$segment"
    rename_args=(--rename-manifest-package "$package")
    case "$label" in @*) ;; *) label="$label ($variant)" ;; esac
fi

mode_suffix=''; [ "$debug" = 0 ] || mode_suffix=-debug
build="$root/build/$abi-$app_full$mode_suffix"
out="$root/out"
apk="$out/$app_full$mode_suffix.apk"

echo "SDK         $sdk"
echo "NDK         $(basename "$ndk")"
echo "build-tools $(basename "$build_tools")"
echo "platform    android-$target_sdk   abi ${abis[*]}   minSdk $min_sdk   stl $stl"
echo "ime bridge  $([ ${#ime[@]} -gt 0 ] && echo "javac $javac" || echo 'off: no JDK found (set JAVA_HOME)')"
echo
echo "app         $app_full   $package   \"$label\""
echo "project     $project"
[ -z "$variant" ] || echo "variant     $variant"
[ "$debug" = 0 ] || echo "mode        debug (-O0 -g, debuggable, dilc --debug-lines)"
echo

[ "$clean" = 0 ] || rm -rf "$build"
clear_moved_dil_build "$build" "$project"
mkdir -p "$out"
if [ "$variant_fallback" = 1 ] || [ "$label_from_central" = 1 ]; then
    mkdir -p "$build/gen"
    label_args=(); [ "$label_from_central" = 0 ] || label_args=(--label "$label")
    python3 "$root/tools/linux/manifest_variant.py" "$manifest" "$variant" "$build/gen/AndroidManifest.variant.xml" \
        ${label_args[@]+"${label_args[@]}"}
    manifest="$build/gen/AndroidManifest.variant.xml"
fi

"$cmake" -S "$project" -B "$build" -G Ninja \
    -DCMAKE_MAKE_PROGRAM="$ninja" \
    -DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI="$abi" -DANDROID_PLATFORM="android-$min_sdk" -DANDROID_STL="$stl" \
    -DDIL_APP_VARIANT="$variant" -DCMAKE_BUILD_TYPE=MinSizeRel -DDIL_DEBUG=$([ "$debug" = 1 ] && echo ON || echo OFF) "$dil_local_def" \
    ${ime[@]+"${ime[@]}"}
"$cmake" --build "$build"

so_in="$build/libmain.so" so_out="$build/libmain.stripped.so"
"$strip" --strip-all -o "$so_out" "$so_in"

# Every other lane: the same project again for that ABI; only its libmain.so and shared libs are used.
lanes=() lane_abis=() lane_builds=()
for a in "${abis[@]:1}"; do
    lane="$root/build/$a-$app_full$mode_suffix"
    [ "$clean" = 0 ] || rm -rf "$lane"
    clear_moved_dil_build "$lane" "$project"
    echo "lane        $a -> $lane"
    "$cmake" -S "$project" -B "$lane" -G Ninja \
        -DCMAKE_MAKE_PROGRAM="$ninja" \
        -DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" \
        -DANDROID_ABI="$a" -DANDROID_PLATFORM="android-$min_sdk" -DANDROID_STL="$stl" \
        -DDIL_APP_VARIANT="$variant" -DCMAKE_BUILD_TYPE=MinSizeRel -DDIL_DEBUG=$([ "$debug" = 1 ] && echo ON || echo OFF) "$dil_local_def" \
        ${ime[@]+"${ime[@]}"}
    "$cmake" --build "$lane"
    "$strip" --strip-all -o "$lane/libmain.stripped.so" "$lane/libmain.so"
    lanes+=(--lane "$a" "$lane/libmain.stripped.so" "$lane/gen")
    lane_abis+=("$a") lane_builds+=("$lane")
done

apk_raw="$out/raw.apk" apk_aligned="$out/aligned.apk"
rm -f "$apk_raw" "$apk_aligned" "$apk"

res_dir="$project/res"
[ -z "$variant" ] || [ ! -d "$project/res.$variant" ] || res_dir="$project/res.$variant"
res_args=()
if [ -d "$res_dir" ]; then
    "$aapt2" compile --dir "$res_dir" -o "$build/compiled-res.zip"
    res_args=(-R "$build/compiled-res.zip")
    echo "resources   $res_dir"
fi

# dil_app(... TARGET_SDK n) writes gen/dil_target_sdk.txt; --target-sdk wins over it.
if [ "$target_sdk_asked" -le 0 ] && [ -f "$build/gen/dil_target_sdk.txt" ]; then
    set_target_sdk "$(tr -d '[:space:]' < "$build/gen/dil_target_sdk.txt")" 'dil_app(TARGET_SDK)'
fi
echo "targetSdk   $target_sdk$([ "$target_sdk" = "$newest_sdk" ] || echo "   (pinned; newest installed android-$newest_sdk)")   jar $android_jar"

version_args=() expect_name='' expect_code=''
if [ -f "$build/gen/dil_version.txt" ]; then
    IFS=$'\t' read -r expect_name expect_code < "$build/gen/dil_version.txt" || true
    if [ -n "$expect_name" ] && [ -n "$expect_code" ]; then
        version_args=(--version-name "$expect_name" --version-code "$expect_code")
        echo "version     $expect_name ($expect_code)"
    fi
fi

app_dex=()
if [ -d "$build/gen/dil_app_dex" ]; then
    while IFS= read -r f; do app_dex+=("$f"); done < <(
        ls "$build"/gen/dil_app_dex/classes*.dex 2>/dev/null | python3 -c '
import sys, re, os
fs = [l.strip() for l in sys.stdin if l.strip()]
def k(f):
    b = os.path.basename(f)[:-4]
    return 1 if b == "classes" else int(re.sub("classes", "", b))
print("\n".join(sorted(fs, key=k)))')
fi

# A debug build is debuggable: run-as and an lldb-server running as the app need it.
if [ "$debug" = 1 ]; then
    mkdir -p "$build/gen"
    python3 - "$manifest" "$build/gen/AndroidManifest.debug.xml" <<'PY'
import sys, xml.etree.ElementTree as ET
A = 'http://schemas.android.com/apk/res/android'
ET.register_namespace('android', A)
t = ET.parse(sys.argv[1])
t.getroot().find('application').set('{%s}debuggable' % A, 'true')
t.write(sys.argv[2], encoding='utf-8', xml_declaration=True)
PY
    manifest="$build/gen/AndroidManifest.debug.xml"
fi
link_manifest="$manifest"
adds="$build/gen/dil_manifest_additions.txt"
if [ -f "$adds" ]; then
    link_manifest="$build/gen/AndroidManifest.merged.xml"
    python3 "$root/tools/linux/merge_manifest.py" "$manifest" "$adds" "$package" \
        "$([ ${#app_dex[@]} -gt 0 ] && echo 1 || echo 0)" "$link_manifest"
    echo "manifest    merged with $(grep -c '[^[:space:]]' "$adds") fragment(s) -> $link_manifest"
elif [ ${#app_dex[@]} -gt 0 ] && [ "$has_code_attr" = false ]; then
    echo "warning: $manifest_leaf says hasCode=\"false\" but the APK has a classes.dex" >&2
fi

# Library resources (PUSH: Firebase's AARs), "<package>TAB<res dir>" per line.
lib_res_args=()
aar_list="$build/gen/dil_aar_res.txt"
if [ -f "$aar_list" ] && grep -q '[^[:space:]]' "$aar_list"; then
    lib_compiled="$build/compiled-lib-res"; rm -rf "$lib_compiled"; mkdir -p "$lib_compiled"
    r_java="$build/gen/r-java"; rm -rf "$r_java"; mkdir -p "$r_java"
    i=0 pkgs=()
    while IFS=$'\t' read -r p d; do
        [ -n "$p" ] || continue
        flat="$lib_compiled/lib$(printf %03d $i).zip"; i=$((i + 1))
        "$aapt2" compile --dir "$d" -o "$flat"
        lib_res_args+=(-R "$flat"); pkgs+=("$p")
    done < "$aar_list"
    extra_pkgs="$(printf '%s\n' "${pkgs[@]}" | sort -u | paste -sd: -)"
    lib_res_args+=(--auto-add-overlay --java "$r_java" --extra-packages "$extra_pkgs")
    echo "resources   $i librar$([ $i = 1 ] && echo y || echo ies) (AAR)"
fi

"$aapt2" link -o "$apk_raw" -I "$android_jar" --manifest "$link_manifest" \
    --min-sdk-version "$min_sdk" --target-sdk-version "$target_sdk" \
    ${version_args[@]+"${version_args[@]}"} ${rename_args[@]+"${rename_args[@]}"} ${lib_res_args[@]+"${lib_res_args[@]}"} ${res_args[@]+"${res_args[@]}"}

if [ ${#lib_res_args[@]} -gt 0 ]; then
    [ -n "$javac" ] || die "PUSH needs a JDK for the libraries' R classes (set JAVA_HOME)"
    r_classes="$build/r-classes" r_dex="$build/r-dex"
    rm -rf "$r_classes" "$r_dex"; mkdir -p "$r_classes" "$r_dex"
    find "$r_java" -name R.java > "$build/r-sources.txt"
    "$javac" -source 8 -target 8 -Xlint:-options -nowarn -encoding UTF-8 -d "$r_classes" @"$build/r-sources.txt"
    { printf '%s\n' --release --min-api "$min_sdk" --lib "$android_jar" --output "$r_dex"
      find "$r_classes" -name '*.class'; } > "$build/r-d8-args.txt"
    "$d8" @"$build/r-d8-args.txt"
    for f in "$r_dex"/classes*.dex; do app_dex+=("$f"); done
fi

python3 "$root/tools/linux/apk_pack.py" "$apk_raw" "$abi" "$so_out" "$build/gen" ${lanes[@]+"${lanes[@]}"} \
    ${app_dex[@]+"${app_dex[@]}"}

"$zipalign" -f 4 "$apk_raw" "$apk_aligned"

ks="$root/keys/debug.keystore"
if [ ! -f "$ks" ] && [ -z "${DIL_KEYSTORE:-}" ]; then
    # only with DIL_MAKE_DEBUG_KEY=1: the check above stopped the build otherwise
    command -v keytool >/dev/null || [ -z "${JAVA_HOME:-}" ] || export PATH="$JAVA_HOME/bin:$PATH"
    command -v keytool >/dev/null || die "keytool not found; set JAVA_HOME or supply keys/debug.keystore"
    echo "generating keys/debug.keystore"
    mkdir -p "$root/keys"
    keytool -genkeypair -keystore "$ks" -storepass android -keypass android -alias androiddebugkey \
        -keyalg RSA -keysize 2048 -validity 10000 -dname 'CN=Android Debug,O=Android,C=US'
fi

ks_alias=androiddebugkey ks_pass=android key_pass=android
if [ -n "${DIL_KEYSTORE:-}" ]; then
    [ -f "$DIL_KEYSTORE" ] || die "DIL_KEYSTORE names no file: $DIL_KEYSTORE"
    [ -n "${DIL_KEY_ALIAS:-}" ] && [ -n "${DIL_STORE_PASS:-}" ] || die "DIL_KEYSTORE needs DIL_KEY_ALIAS and DIL_STORE_PASS"
    ks="$DIL_KEYSTORE" ks_alias="$DIL_KEY_ALIAS" ks_pass="$DIL_STORE_PASS" key_pass="${DIL_KEY_PASS:-$DIL_STORE_PASS}"
fi
# The passwords reach apksigner and jarsigner through the environment, never on a command line, where a CI log
# that echoes commands -- or anyone listing processes -- would see them.
export DIL_SIGN_KS_PASS_="$ks_pass" DIL_SIGN_KEY_PASS_="$key_pass"
"$apksigner" sign --ks "$ks" --ks-key-alias "$ks_alias" --ks-pass env:DIL_SIGN_KS_PASS_ --key-pass env:DIL_SIGN_KEY_PASS_ \
    --min-sdk-version "$min_sdk" \
    --v1-signing-enabled false --v2-signing-enabled true --v3-signing-enabled false \
    --out "$apk" "$apk_aligned"
rm -f "$apk_raw" "$apk_aligned"

echo
printf '%-28s %10s bytes\n' 'libmain.so (unstripped)' "$(size_of "$so_in")"
printf '%-28s %10s bytes\n' 'libmain.so (stripped)' "$(size_of "$so_out")"
printf '%-28s %10s bytes\n' 'APK' "$(size_of "$apk")"
echo
echo "-> $apk"

# A debug build's symbols: the unstripped libraries LLDB reads (paired with the APK's by build id) and the .dilmap files.
if [ "$debug" = 1 ]; then
    sym="$out/$app_full-debug-symbols"; rm -rf "$sym"; mkdir -p "$sym/$abi"
    cp "$so_in" "$sym/$abi/libmain.so"
    for i in ${lane_abis[@]+"${!lane_abis[@]}"}; do
        mkdir -p "$sym/${lane_abis[$i]}"; cp "${lane_builds[$i]}/libmain.so" "$sym/${lane_abis[$i]}/libmain.so"
    done
    if ls "$build"/gen/*.dilmap >/dev/null 2>&1; then mkdir -p "$sym/dilmap"; cp "$build"/gen/*.dilmap "$sym/dilmap/"; fi
    printf '{"package": "%s", "project": "%s", "abi": "%s", "apk": "%s"}\n' "$package" "$project" "$abi" "$apk" > "$sym/debug-target.json"
    echo "-> $sym"
fi

# --aab: the App Bundle Play takes, and the native debug symbols.
if [ "${aab:-0}" = 1 ]; then
    work="$build/aab"; rm -rf "$work"; mkdir -p "$work"
    "$aapt2" link --proto-format -o "$work/proto.apk" -I "$android_jar" --manifest "$link_manifest" \
        --min-sdk-version "$min_sdk" --target-sdk-version "$target_sdk" \
        ${version_args[@]+"${version_args[@]}"} ${rename_args[@]+"${rename_args[@]}"} ${lib_res_args[@]+"${lib_res_args[@]}"} ${res_args[@]+"${res_args[@]}"}
    python3 "$root/tools/linux/aab_pack.py" "$work/proto.apk" "$work/base.zip" "$abi" "$so_out" "$build/gen" \
        ${lanes[@]+"${lanes[@]}"} ${app_dex[@]+"${app_dex[@]}"}
    aab_out="$out/$app_full.aab"
    java -jar "$BUNDLETOOL_JAR" build-bundle --modules="$work/base.zip" --output="$aab_out" \
        --config="$root/tools/android/BundleConfig.json" --overwrite
    jarsigner -keystore "$ks" -storepass:env DIL_SIGN_KS_PASS_ -keypass:env DIL_SIGN_KEY_PASS_ -sigalg SHA256withRSA -digestalg SHA-256 \
        "$aab_out" "$ks_alias" >/dev/null
    symbols="$out/$app_full-native-debug-symbols.zip"
    symbol_lanes=()
    for i in ${lane_abis[@]+"${!lane_abis[@]}"}; do symbol_lanes+=("${lane_abis[$i]}" "${lane_builds[$i]}/libmain.so"); done
    python3 - "$symbols" "$abi" "$so_in" ${symbol_lanes[@]+"${symbol_lanes[@]}"} <<'PY'
import sys, zipfile
out, rest = sys.argv[1], sys.argv[2:]
with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
    for abi, so in zip(rest[0::2], rest[1::2]):
        z.write(so, f'{abi}/libmain.so')
PY
    printf '%-28s %10s bytes\n' 'AAB' "$(size_of "$aab_out")"
    printf '%-28s %10s bytes\n' 'native debug symbols' "$(size_of "$symbols")"
    echo "-> $aab_out"
fi

if [ "$install" = 1 ]; then   # (adb and the device: found before the build)
    echo; echo "installing to ${serial:-the attached device}"
    "$adb" ${target[@]+"${target[@]}"} install -r "$apk"
    if [ -n "$expect_name" ]; then
        dump="$("$adb" ${target[@]+"${target[@]}"} shell dumpsys package "$package")"
        got_name="$(sed -n 's/.*versionName=\([^ ]*\).*/\1/p' <<<"$dump" | head -1)"
        got_code="$(sed -n 's/.*versionCode=\([0-9]*\).*/\1/p' <<<"$dump" | head -1)"
        { [ "$got_name" = "$expect_name" ] && [ "$got_code" = "$expect_code" ]; } || \
            die "installed $package reports versionName=$got_name versionCode=$got_code, expected $expect_name ($expect_code)"
        echo "verified    dumpsys package: versionName=$got_name versionCode=$got_code"
    fi
    "$adb" ${target[@]+"${target[@]}"} shell am start -n "$package/$activity"
fi
