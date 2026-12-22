#!/bin/sh
# Probe cases of the 2026-10-01 dilc review. Each .dil goes through dilc and,
# where dilc succeeds, the C++ it wrote is syntax-checked with the NDK's clang
# (as tests/regress/cases-0930/run.sh does). Probes, not a suite: read the
# output against README.md.
#
#   sh tests/regress/cases-1001/run.sh [path/to/dilc.exe] [case-glob]
set -u
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
DILC=${1:-$ROOT/build/dilc/bin/dilc.exe}
GLOB=${2:-[a-z]*}
OUT=$ROOT/build/dil-review-1001
CASES=$ROOT/tests/regress/cases-1001
mkdir -p "$OUT"

SDK=${ANDROID_SDK_ROOT:-${ANDROID_HOME:-$LOCALAPPDATA/Android/Sdk}}
NDK=$(ls -d "$SDK"/ndk/* 2>/dev/null | sort -V | tail -1)
CLANG="$NDK/toolchains/llvm/prebuilt/windows-x86_64/bin/clang++.exe"

check() {
    [ -f "$1" ] || return 0
    "$CLANG" --target=aarch64-linux-android24 -fsyntax-only -std=c++17 \
        -fno-exceptions -fno-rtti -Wall -Wextra -DDIL_TEST_HOOKS -I"$ROOT" -I"$OUT" -I"$CASES" "$1" 2>&1 |
        grep "error\|warning" | head -${LINES_MAX:-8}
}

cd "$ROOT"
for f in "$CASES"/$GLOB.dil; do
    n=$(basename "$f" .dil)
    echo "=== $n"
    rm -f "$OUT/$n.dil.cpp" "$OUT/$n.dil.h"
    "$DILC" "$f" -o "$OUT" ${DILC_FLAGS:-} 2>&1 | head -${LINES_MAX:-12}
    echo "    [dilc exit ${PIPESTATUS:-?}]"
    check "$OUT/$n.dil.cpp"
done
