#!/usr/bin/env bash
# Checks what building DIL apps for iOS and iPadOS on this Mac needs, and says what is missing with the
# line that gets it. Changes nothing.
#   tools/ios/bootstrap.sh
set -uo pipefail
missing=() notes=()
have() { command -v "$1" >/dev/null 2>&1; }
ok()   { printf '  ok   %-16s %s\n' "$1" "$2"; }
miss() { printf '  MISSING %-13s %s\n' "$1" "$2"; missing+=("$1"); }
opt()  { printf '  --   %-16s %s\n' "$1" "$2"; notes+=("$1"); }

echo "host tools"
if xcrun --find clang >/dev/null 2>&1; then ok clang "$(xcrun --find clang) ($(xcode-select -p))"
else miss clang "Xcode: xcode-select --install is not enough for iOS SDKs; install Xcode from the App Store"; fi
for t in cmake ninja; do if have $t; then ok $t "$(command -v $t)"; else miss $t "brew install $t"; fi; done
if have python3; then ok python3 "$(python3 -V 2>&1)"; else miss python3 "xcode-select --install"; fi
have sips && ok sips "$(command -v sips) (the icons)" || miss sips "ships with macOS"
have codesign && ok codesign "$(command -v codesign)" || miss codesign "ships with Xcode's tools"

echo
echo "SDKs (xcodebuild -showsdks)"
sdks="$(xcodebuild -showsdks 2>/dev/null)"
echo "$sdks" | grep -q 'iphoneos[0-9]' && ok iphoneos "$(echo "$sdks" | grep -o 'iphoneos[0-9.]*' | head -1)" \
    || miss iphoneos "Xcode > Settings > Components: the iOS platform"
echo "$sdks" | grep -q 'iphonesimulator[0-9]' && ok iphonesimulator "$(echo "$sdks" | grep -o 'iphonesimulator[0-9.]*' | head -1)" \
    || miss iphonesimulator "Xcode > Settings > Components: the iOS Simulator runtime"

echo
echo "simulator (xcrun simctl)"
if xcrun simctl list runtimes 2>/dev/null | grep -q 'iOS'; then ok runtime "$(xcrun simctl list runtimes | grep iOS | head -1 | sed 's/ *(.*//')"
else miss runtime "xcodebuild -downloadPlatform iOS"; fi
if xcrun simctl list devices available 2>/dev/null | grep -q 'iPhone'; then ok iPhone "$(xcrun simctl list devices available | grep -c 'iPhone') device type(s)"
else miss iPhone "xcrun simctl create 'iPhone 17 Pro' com.apple.CoreSimulator.SimDeviceType.iPhone-17-Pro <runtime>"; fi
xcrun simctl list devices available 2>/dev/null | grep -q 'iPad' && ok iPad "$(xcrun simctl list devices available | grep -c 'iPad') device type(s)" \
    || opt iPad "no iPad simulator: the iPad checks of tools/ios/sim-shots.sh are skipped"

echo
echo "Metal"
if xcrun -sdk iphoneos metal --version >/dev/null 2>&1; then ok metal "$(xcrun -sdk iphoneos metal --version 2>/dev/null | head -1) (tools/macos/msl-cases.sh --sdk iphoneos)"
else opt metal "the Metal toolchain (dev only): xcodebuild -downloadComponent MetalToolchain"; fi
echo "  note  no Metal device in a virtual machine, in the simulator either: the simulator draws through OpenGL ES 3"

echo
echo "signing a device build"
ids="$(security find-identity -p codesigning -v 2>/dev/null | grep -c 'Apple Development\|iPhone Developer' || true)"
if [ "${ids:-0}" -gt 0 ]; then ok identity "$ids Apple Development identity(ies): security find-identity -p codesigning"
else opt identity "none: Xcode > Settings > Accounts, sign in, Manage Certificates > + Apple Development (the free Personal Team will do)"; fi
ls ~/Library/MobileDevice/Provisioning\ Profiles/*.mobileprovision >/dev/null 2>&1 && ok profile "a provisioning profile is installed (build.sh --profile FILE)" \
    || opt profile "none: build a throwaway app once in Xcode with your team, then --profile its .mobileprovision"
if xcrun devicectl list devices 2>/dev/null | grep -qi 'connected\|available'; then ok device "$(xcrun devicectl list devices 2>/dev/null | sed -n '3p')"
else opt device "no device attached (a VMware guest needs USB pass-through, or Wi-Fi pairing after the first USB one)"; fi
echo
if [ ${#missing[@]} -gt 0 ]; then echo "missing: ${missing[*]}"; exit 1; fi
[ ${#notes[@]} -eq 0 ] || echo "optional, not found: ${notes[*]}"
echo "everything needed for the simulator is here"
