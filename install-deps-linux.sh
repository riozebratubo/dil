#!/usr/bin/env bash
# Installs what building DIL apps on Linux (Debian/Ubuntu) needs: clang, lld, CMake, Ninja and the
# AppImage tools, and the Debian 11 sysroot(s) the Linux target compiles against
# (tools/linux/install-linux-deps.sh); then a JDK 17 and the Android SDK with its build components
# (APKs); and Python's Pillow (some test suites). Safe to run again: what is there is left alone.
#
#   ./install-deps-linux.sh [--help] [--no-android] [--arch x86_64|aarch64|both] [--video] [--dry-run]
#
#   --no-android   skip the JDK and the Android SDK
#   --arch         which sysroot(s) to make (default: this machine's)
#   --video        also what FFmpeg is built with, for apps with VIDEO (make, meson, ninja, pkg-config,
#                  libva-dev, libdrm-dev; nasm on x86_64): the first such build makes it once
#   --dry-run      print what would be done; change nothing
#
# The Android SDK goes to $ANDROID_HOME (or $ANDROID_SDK_ROOT), else ~/Android/Sdk, where build.sh
# looks. docs/BUILD_ENVIRONMENT.md has the steps by hand; tools/linux/bootstrap.sh checks them.
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
android=1 arch="$(uname -m)" video=0 dry=0
while [ $# -gt 0 ]; do
    case "$1" in
        --no-android) android=0; shift ;;
        --arch) [ $# -ge 2 ] || { echo "install-deps-linux: --arch needs a value" >&2; exit 2; }; arch="$2"; shift 2 ;;
        --video) video=1; shift ;;
        --dry-run) dry=1; shift ;;
        -h|--help) sed -n '2,/^set -e/p' "${BASH_SOURCE[0]}" | sed '$d' | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "install-deps-linux: unknown option $1 (see --help)" >&2; exit 2 ;;
    esac
done
case "$arch" in x86_64|aarch64|both) ;; *) echo "install-deps-linux: --arch is x86_64, aarch64 or both" >&2; exit 2 ;; esac

cmdline_tools_url='https://dl.google.com/android/repository/commandlinetools-linux-11076708_latest.zip'
android_packages=(platform-tools "platforms;android-35" "build-tools;35.0.0" "ndk;27.0.12077973")

run() { echo "   > $*"; [ "$dry" = 1 ] || "$@"; }
sudo=''; [ "$(id -u)" = 0 ] || sudo=sudo
command -v apt-get > /dev/null || { echo "install-deps-linux: apt-get not found; docs/BUILD_ENVIRONMENT.md lists the packages" >&2; exit 1; }

echo "== the Linux target: host tools and the sysroot(s)"
if [ "$dry" = 1 ]; then
    echo "   > tools/linux/install-linux-deps.sh --arch $arch"
else
    "$root/tools/linux/install-linux-deps.sh" --arch "$arch"
fi

echo "== Python's Pillow (some test suites draw their images with it)"
run $sudo apt-get install -y python3-pil

if [ "$video" = 1 ]; then
    echo "== FFmpeg's build tools (the first app with VIDEO builds it once)"
    vpkgs=(make meson ninja-build pkg-config libva-dev libdrm-dev xz-utils)
    [ "$(uname -m)" != x86_64 ] || vpkgs+=(nasm)
    run $sudo apt-get install -y "${vpkgs[@]}"
fi

if [ "$android" = 1 ]; then
    echo "== JDK 17"
    run $sudo apt-get install -y openjdk-17-jdk-headless unzip curl

    echo "== the Android SDK"
    sdk="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-$HOME/Android/Sdk}}"
    sm="$sdk/cmdline-tools/latest/bin/sdkmanager"
    if [ ! -x "$sm" ]; then
        echo "   the command-line tools -> $sdk/cmdline-tools/latest"
        if [ "$dry" = 0 ]; then
            tmp="$(mktemp -d)"
            curl -fsSL "$cmdline_tools_url" -o "$tmp/tools.zip"
            unzip -q "$tmp/tools.zip" -d "$tmp"
            mkdir -p "$sdk/cmdline-tools"
            mv "$tmp/cmdline-tools" "$sdk/cmdline-tools/latest"
            rm -rf "$tmp"
        fi
    else
        echo "   ok: $sm"
    fi
    echo "   licences: accepted (sdkmanager --licenses)"
    [ "$dry" = 1 ] || yes | "$sm" --sdk_root="$sdk" --licenses > /dev/null || true
    run "$sm" --sdk_root="$sdk" "${android_packages[@]}"
    [ -n "${ANDROID_HOME:-}" ] || echo "   note: add  export ANDROID_HOME=\"$sdk\"  to your shell profile if build.sh does not find it"
fi

echo
echo "done; check with tools/linux/bootstrap.sh$([ "$android" = 1 ] || echo ' --no-android'), then ./build.sh --platform linux samples/blank"
