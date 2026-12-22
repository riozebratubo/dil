#!/usr/bin/env bash
# Checks what building DIL apps on this machine needs, and says what is missing
# with the apt line that gets it. Changes nothing.
#   tools/linux/bootstrap.sh [--linux] [--no-android]
#   --linux: also what the Linux target needs; --no-android: not what the APKs need
set -uo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
linux=0 android=1
for a in "$@"; do
    case "$a" in
        --linux) linux=1 ;;
        --no-android) android=0 ;;
        *) echo "usage: bootstrap.sh [--linux] [--no-android]" >&2; exit 2 ;;
    esac
done
missing=() apt=() notes=()

need() {   # need <command> <apt package> [why]
    if command -v "$1" >/dev/null 2>&1; then printf '  ok   %-14s %s\n' "$1" "$(command -v "$1")"
    else printf '  MISSING %-11s %s\n' "$1" "${3:-}"; missing+=("$1"); apt+=("$2"); fi
}
opt() {    # opt <command> <apt package> <why>
    if command -v "$1" >/dev/null 2>&1; then printf '  ok   %-14s %s\n' "$1" "$(command -v "$1")"
    else printf '  --   %-14s not found: %s\n' "$1" "$3"; notes+=("$2"); fi
}

echo "host tools"
need clang clang
need clang++ clang
ndk_lld="$(ls "${ANDROID_NDK_HOME:-/nonexistent}"/toolchains/llvm/prebuilt/*/bin/ld.lld "$HOME"/android-ndk-*/android-ndk-*/toolchains/llvm/prebuilt/*/bin/ld.lld "${ANDROID_HOME:-$HOME/Android/Sdk}"/ndk/*/toolchains/llvm/prebuilt/*/bin/ld.lld 2>/dev/null | tail -1)"
if command -v ld.lld >/dev/null; then printf '  ok   %-14s %s\n' ld.lld "$(command -v ld.lld)"
elif [ -n "$ndk_lld" ]; then printf '  ok   %-14s %s (the NDK'"'"'s; the Linux target uses it)\n' ld.lld "$ndk_lld"
else printf '  MISSING %-11s the Linux target links with lld\n' ld.lld; missing+=(ld.lld); apt+=(lld); fi
need cmake cmake
need ninja ninja-build
need python3 python3
need unzip unzip
need curl curl "fetches the AppImage runtime"
need mksquashfs squashfs-tools "packs the AppImage"
need llvm-strip llvm "strips the Linux binary"
need make make
need git git "installs the DIL version an app's Manifest.json names"
echo
if [ "$android" = 1 ]; then
    echo "Android (build.sh)"
    sdk="${ANDROID_SDK_ROOT:-${ANDROID_HOME:-}}"; [ -n "$sdk" ] || sdk="$HOME/Android/Sdk"
    if [ -d "$sdk" ]; then echo "  ok   SDK            $sdk"; else echo "  MISSING SDK        set ANDROID_HOME (Android Studio's sdkmanager)"; missing+=(sdk); fi
    ndk="${ANDROID_NDK_HOME:-}"
    [ -n "$ndk" ] || for d in "$HOME"/android-ndk-*/android-ndk-* "$HOME"/android-ndk-* "$sdk"/ndk/*; do [ -f "$d/build/cmake/android.toolchain.cmake" ] && ndk="$d"; done
    if [ -n "$ndk" ]; then echo "  ok   NDK            $ndk"; else echo "  MISSING NDK        set ANDROID_NDK_HOME (r27 or newer)"; missing+=(ndk); fi
    bt="$(ls -d "$sdk"/build-tools/*/ 2>/dev/null | sort -V | tail -1)"
    for t in aapt2 zipalign apksigner d8; do
        if [ -n "$bt" ] && [ -e "${bt}$t" ]; then echo "  ok   $t$(printf '%*s' $((14 - ${#t})) '') ${bt}$t"; else echo "  MISSING $t        (SDK build-tools)"; missing+=("$t"); fi
    done
    jdk=""
    for c in "${JAVA_HOME:+$JAVA_HOME/bin/javac}" "$(command -v javac 2>/dev/null)" "$HOME"/OpenJDK*/*/bin/javac /usr/lib/jvm/*/bin/javac; do
        [ -n "$c" ] && [ -x "$c" ] && "$c" -version >/dev/null 2>&1 && { jdk="$c"; break; }
    done
    if [ -n "$jdk" ]; then echo "  ok   javac          $jdk"; else echo "  MISSING javac      a JDK 17 (apt: openjdk-17-jdk-headless); apksigner and d8 need java too"; apt+=(openjdk-17-jdk-headless); fi
    opt adb android-sdk-platform-tools-common "needed for --install / deploy.sh"
fi

if [ "$linux" = 1 ]; then
    echo
    echo "Linux target"
    opt qemu-aarch64 qemu-user "runs the aarch64 builds (decision 4); tools/linux/make-sysroot.py can fetch a static one"
    opt qemu-aarch64-static qemu-user-static "same, static"
    opt dbus-daemon dbus "the D-Bus conformance suite"
    opt gdbus libglib2.0-bin "the D-Bus conformance suite compares against it"
    opt busctl systemd "same"
    opt Xephyr xserver-xephyr "the nested X11 check (L4)"
    opt weston weston "a headless compositor for the suites (L14)"
    opt spirv-val spirv-tools "dev tool only: validates dilc's SPIR-V"
    opt podman podman "the clean-machine check (L15)"
    opt wayland-scanner libwayland-bin "generates the Wayland protocol code (or use the sysroot's)"
    for s in "$root"/build/sysroot-x86_64 "$root"/build/sysroot-aarch64; do
        if [ -d "$s/usr/include" ]; then echo "  ok   sysroot        $s"; else echo "  --   sysroot        $s missing: tools/linux/make-sysroot.py $(basename "$s" | sed s/sysroot-//)"; fi
    done
fi
echo
if [ ${#missing[@]} -gt 0 ] || [ ${#apt[@]} -gt 0 ]; then
    echo "missing: ${missing[*]:-}"
    [ ${#apt[@]} -eq 0 ] || echo "install:  sudo apt install $(printf '%s\n' "${apt[@]}" | sort -u | tr '\n' ' ')"
    exit 1
fi
[ ${#notes[@]} -eq 0 ] || echo "optional, not found: $(printf '%s\n' "${notes[@]}" | sort -u | tr '\n' ' ')"
echo "everything needed is here"
