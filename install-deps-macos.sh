#!/usr/bin/env bash
# Installs what building DIL apps on a Mac needs: Xcode's command-line tools (the compiler and the
# macOS SDK), CMake and Ninja (Homebrew); then a JDK 17 and the Android SDK with its build components
# (APKs); and the development extras (spirv-tools, Pillow). Safe to run again.
#
#   ./install-deps-macos.sh [--no-android] [--no-extras] [--video] [--dry-run]
#
#   --video   also what FFmpeg is built with, for apps with VIDEO (meson, pkg-config; nasm on Intel)
#
# Needs Homebrew (https://brew.sh); it says so and stops if it is missing. iOS builds need the full
# Xcode app from the App Store (the command-line tools alone have no iOS SDK): this script cannot
# install it, and says so when it is missing. docs/BUILD_ENVIRONMENT.md (Parts 3 and 4) has the steps
# by hand; tools/macos/bootstrap.sh and tools/ios/bootstrap.sh check them.
set -euo pipefail
android=1 extras=1 video=0 dry=0
while [ $# -gt 0 ]; do
    case "$1" in
        --no-android) android=0; shift ;;
        --no-extras) extras=0; shift ;;
        --video) video=1; shift ;;
        --dry-run) dry=1; shift ;;
        *) echo "install-deps-macos: unknown option $1" >&2; exit 2 ;;
    esac
done
android_packages=(platform-tools "platforms;android-35" "build-tools;35.0.0" "ndk;27.3.13750724")
run() { echo "   > $*"; [ "$dry" = 1 ] || "$@"; }

echo "== Xcode's command-line tools"
if xcode-select -p > /dev/null 2>&1; then
    echo "   ok: $(xcode-select -p)"
else
    run xcode-select --install
    echo "   finish the installer that opened, then run this script again"
    [ "$dry" = 1 ] || exit 1
fi
if [ ! -d /Applications/Xcode.app ]; then
    echo "   note: no /Applications/Xcode.app -- macOS builds do not need it; iOS builds do (App Store)"
fi

command -v brew > /dev/null || { echo "install-deps-macos: Homebrew is needed: https://brew.sh" >&2; exit 1; }
brew_install() { # <formula>...: the ones not installed yet
    local f todo=()
    for f in "$@"; do brew list --formula "$f" > /dev/null 2>&1 && echo "   ok: $f" || todo+=("$f"); done
    [ ${#todo[@]} -eq 0 ] || run brew install "${todo[@]}"
}

echo "== CMake and Ninja"
brew_install cmake ninja

if [ "$video" = 1 ]; then
    echo "== FFmpeg's build tools (the first app with VIDEO builds it once)"
    brew_install meson pkg-config
    [ "$(uname -m)" != x86_64 ] || brew_install nasm
fi

if [ "$android" = 1 ]; then
    echo "== JDK 17"
    brew_install openjdk@17
    echo "== the Android SDK"
    if brew list --cask android-commandlinetools > /dev/null 2>&1; then echo "   ok: android-commandlinetools"
    else run brew install --cask android-commandlinetools; fi
    sdk="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-$HOME/Library/Android/sdk}}"
    jdk="$(brew --prefix)/opt/openjdk@17"
    export JAVA_HOME="${JAVA_HOME:-$jdk/libexec/openjdk.jdk/Contents/Home}"
    sm="$(command -v sdkmanager || echo "$(brew --prefix)/bin/sdkmanager")"
    echo "   licences: accepted (sdkmanager --licenses)"
    [ "$dry" = 1 ] || yes | "$sm" --sdk_root="$sdk" --licenses > /dev/null || true
    run "$sm" --sdk_root="$sdk" "${android_packages[@]}"
    echo "   note: build.sh finds a JDK 17 by itself; for sdkmanager by hand: export JAVA_HOME=\$(/usr/libexec/java_home -v 17)"
fi

if [ "$extras" = 1 ]; then
    echo "== development extras: spirv-tools (spirv-cases.sh), Pillow (some test suites)"
    brew_install spirv-tools
    run python3 -m pip install --user --upgrade pillow
    echo "   (the Metal toolchain, for tools/macos/msl-cases.sh only: xcodebuild -downloadComponent MetalToolchain, ~700 MB)"
fi

echo
echo "done; check with tools/macos/bootstrap.sh, then ./build.sh --tools && ./build.sh --platform macos samples/blank"
