#!/usr/bin/env bash
# Checks what building DIL apps on this Mac needs, and says what is missing with the line that
# gets it. Changes nothing.
#   tools/macos/bootstrap.sh [--no-android]   (--no-android: not what the APKs need)
set -uo pipefail
missing=() brew=() casks=() notes=() android=1
case "${1:-}" in '') ;; --no-android) android=0 ;; *) echo "usage: bootstrap.sh [--no-android]" >&2; exit 2 ;; esac

have() { command -v "$1" >/dev/null 2>&1; }
ok()   { printf '  ok   %-14s %s\n' "$1" "$2"; }
miss() { printf '  MISSING %-11s %s\n' "$1" "$2"; missing+=("$1"); }
opt()  { if have "$1"; then ok "$1" "$(command -v "$1")"; else printf '  --   %-14s not found: %s\n' "$1" "$3"; notes+=("$2"); fi; }

echo "host tools (the Mac target: decision 2)"
if xcrun --find clang >/dev/null 2>&1; then ok clang "$(xcrun --find clang) ($(xcode-select -p))"
else miss clang "Xcode, or its command-line tools: xcode-select --install"; fi
if xcrun --find codesign >/dev/null 2>&1 || have codesign; then ok codesign "$(command -v codesign)"; else miss codesign "comes with Xcode's command-line tools"; fi
for t in cmake ninja; do if have $t; then ok $t "$(command -v $t)"; else miss $t "brew install $t"; brew+=("$t"); fi; done
if have git; then ok git "$(command -v git)"; else miss git "xcode-select --install"; fi
if have python3; then ok python3 "$(command -v python3) ($(python3 -V 2>&1))"; else miss python3 "xcode-select --install"; fi
if xcrun --find metal >/dev/null 2>&1 && xcrun metal -v >/dev/null 2>&1; then ok metal "$(xcrun --find metal)"
else printf '  --   %-14s the Metal toolchain (dev only: tools/macos/msl-cases.sh validates with it): xcodebuild -downloadComponent MetalToolchain\n' metal; fi
python3 -c 'import PIL' 2>/dev/null && ok Pillow "(python3)" || printf '  --   %-14s a few dtest suites draw their images with it: pip3 install --user pillow\n' Pillow
opt spirv-val spirv-tools "dev tool only: tools/linux/spirv-cases.sh validates dilc's SPIR-V"
echo
if [ "$android" = 1 ]; then
    echo "Android (build.sh, from this Mac)"
    sdk="${ANDROID_SDK_ROOT:-${ANDROID_HOME:-}}"; [ -n "$sdk" ] || sdk="$HOME/Library/Android/sdk"
    if [ -d "$sdk" ]; then ok SDK "$sdk"; else miss SDK "set ANDROID_HOME (brew install --cask android-commandlinetools; sdkmanager \"platforms;android-35\" \"build-tools;35.0.0\")"; casks+=(android-commandlinetools); fi
    ndk="${ANDROID_NDK_HOME:-}"
    [ -n "$ndk" ] || for d in "$sdk"/ndk/*; do [ -f "$d/build/cmake/android.toolchain.cmake" ] && ndk="$d"; done
    if [ -n "$ndk" ]; then ok NDK "$ndk"; else miss NDK "sdkmanager \"ndk;27.3.13750724\" (r27 or newer)"; fi
    bt="$(ls -d "$sdk"/build-tools/*/ 2>/dev/null | sort -V | tail -1)"
    for t in aapt2 zipalign apksigner d8; do
        if [ -n "$bt" ] && [ -e "${bt}$t" ]; then ok "$t" "${bt}$t"; else miss "$t" "(SDK build-tools)"; fi
    done
    jdk=""
    for c in "${JAVA_HOME:+$JAVA_HOME/bin/javac}" /usr/local/opt/openjdk@17/bin/javac /opt/homebrew/opt/openjdk@17/bin/javac "$(/usr/libexec/java_home 2>/dev/null)/bin/javac"; do
        [ -n "$c" ] && [ -x "$c" ] && "$c" -version >/dev/null 2>&1 && { jdk="$c"; break; }
    done
    if [ -n "$jdk" ]; then ok javac "$jdk"; else miss javac "a JDK 17: brew install openjdk@17 (apksigner and d8 need java too)"; brew+=(openjdk@17); fi
    opt adb android-platform-tools "needed for --install / deploy.sh"
fi
echo
if [ ${#missing[@]} -gt 0 ]; then
    echo "missing: ${missing[*]}"
    [ ${#brew[@]} -eq 0 ] || echo "install:  brew install $(printf '%s\n' "${brew[@]}" | sort -u | tr '\n' ' ')"
    [ ${#casks[@]} -eq 0 ] || echo "          brew install --cask $(printf '%s\n' "${casks[@]}" | sort -u | tr '\n' ' ')"
    exit 1
fi
[ ${#notes[@]} -eq 0 ] || echo "optional, not found: $(printf '%s\n' "${notes[@]}" | sort -u | tr '\n' ' ')"
echo "everything needed is here"
