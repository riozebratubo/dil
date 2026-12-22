#!/bin/sh
# Probe cases of the 2026-09-30 dilc review. Each .dil goes through dilc and,
# where dilc succeeds, the C++ it wrote is syntax-checked with the NDK's clang
# (as tests/regress/compiler-cases/run.sh does). Probes, not a suite: read
# the output against README.md.
#
#   sh tests/regress/cases-0930/run.sh [path/to/dilc.exe] [case-glob]
set -u
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
DILC=${1:-$ROOT/build/dilc/bin/dilc.exe}
GLOB=${2:-p*}
OUT=$ROOT/build/dil-review-0930
CASES=$ROOT/tests/regress/cases-0930
mkdir -p "$OUT"

SDK=${ANDROID_SDK_ROOT:-${ANDROID_HOME:-$LOCALAPPDATA/Android/Sdk}}
NDK=$(ls -d "$SDK"/ndk/* 2>/dev/null | sort -V | tail -1)
CLANG="$NDK/toolchains/llvm/prebuilt/windows-x86_64/bin/clang++.exe"
FXC=$(ls "/c/Program Files (x86)/Windows Kits/10/bin/"*/x64/fxc.exe 2>/dev/null | tail -1)

check() {
    [ -f "$1" ] || return 0
    "$CLANG" --target=aarch64-linux-android24 -fsyntax-only -std=c++17 \
        -fno-exceptions -fno-rtti -Wall -Wextra -DDIL_TEST_HOOKS -I"$ROOT" -I"$OUT" -I"$CASES" "$1" 2>&1 |
        grep "error\|warning" | head -8
}

cd "$ROOT"
for f in "$CASES"/$GLOB.dil; do
    n=$(basename "$f" .dil)
    echo "=== $n"
    rm -f "$OUT/$n.dil.cpp" "$OUT/$n.dil.h"
    case "$n" in
        *shader*) "$DILC" "$f" -o "$OUT" --hlsl-fxc "$FXC" 2>&1 | head -12 ;;
        *)        "$DILC" "$f" -o "$OUT" 2>&1 | head -12 ;;
    esac
    check "$OUT/$n.dil.cpp"
done
