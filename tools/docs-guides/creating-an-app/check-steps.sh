#!/usr/bin/env bash
# Checks every step snapshot of the CREATING_AN_APP tutorial without a full
# build: dilc over each step's .dil (with its routes and requests), then the
# NDK's clang -fsyntax-only over each step's C++ against the headers dilc wrote.
# Run from the repository root (Git Bash):
#
#     tools/docs-guides/creating-an-app/check-steps.sh [scratch-dir]
#
# Step 9 is samples/habits itself, which build.ps1 samples\habits builds whole.

set -u
ROOT=$(pwd)
T=tools/docs-guides/creating-an-app
S=${1:-${TEMP:-/tmp}/habits-steps}
DILC=build/dilc/bin/dilc.exe
CL="${ANDROID_NDK_CLANG:-$LOCALAPPDATA/Android/Sdk/ndk/27.0.12077973/toolchains/llvm/prebuilt/windows-x86_64/bin/clang++.exe}"

for st in 1 2 3 4 5 6 7 8 9; do
    D=$T/step$st
    G=$S/step$st
    mkdir -p "$G"
    extra=()
    [ -f "$D/ui/routes.nav" ] && extra+=(--routes "$D/ui/routes.nav")
    [ -f "$D/src/quotes.req" ] && extra+=(--requests "$D/src/quotes.req")
    [ -f "$D/src/habits.qry" ] && "$DILC" "$D/src/habits.qry" -o "$G" >/dev/null
    [ -f "$D/ui/routes.nav" ] && "$DILC" "$D/ui/routes.nav" -o "$G" >/dev/null
    for f in "$D"/ui/*.dil; do
        out=$("$DILC" "$f" -o "$G" --controls dil/controls --style material "${extra[@]}" 2>&1 \
              | grep -v "Accessible\|^dilc: route")
        echo "step$st $(basename "$f"): ${out:-ok}"
    done
    for f in "$D"/src/*.cpp; do
        [ -f "$f" ] || continue
        out=$("$CL" --target=aarch64-none-linux-android24 -std=c++17 -fsyntax-only \
              -I"$ROOT" -I"$D" -I"$G" -I"$ROOT/dil/third_party/sqlite" "$f" 2>&1 | grep error | head -3)
        echo "step$st $(basename "$f"): ${out:-ok}"
    done
done
