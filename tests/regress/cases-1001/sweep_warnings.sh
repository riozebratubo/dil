#!/bin/sh
# Probe: every generated .dil.cpp of the apps already built under build/*/gen,
# through the NDK clang with -Wall -Wextra (less the unused-* family), counted
# by warning kind. What the app builds do not turn on.
#
#   sh tests/regress/cases-1001/sweep_warnings.sh [gen-dir...]
set -u
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
SDK=${ANDROID_SDK_ROOT:-${ANDROID_HOME:-$LOCALAPPDATA/Android/Sdk}}
NDK=$(ls -d "$SDK"/ndk/* 2>/dev/null | sort -V | tail -1)
CLANG="$NDK/toolchains/llvm/prebuilt/windows-x86_64/bin/clang++.exe"
OUT=$ROOT/build/dil-review-1001/warnings
mkdir -p "$OUT"
cd "$ROOT"

DIRS=${*:-$(ls -d build/arm64-v8a-*/gen 2>/dev/null)}
for d in $DIRS; do
    app=$(basename "$(dirname "$d")")
    src=converted/${app#arm64-v8a-}
    log="$OUT/$app.txt"
    ls "$d"/*.dil.cpp 2>/dev/null | xargs -P 8 -I{} sh -c \
        "\"$CLANG\" --target=aarch64-linux-android24 -fsyntax-only -std=c++17 -fno-exceptions -fno-rtti \
         -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -Wno-unused-variable \
         -Wno-unused-private-field -Wno-unused-but-set-variable -Wno-unused-lambda-capture \
         -Wno-missing-field-initializers -ferror-limit=0 -I. -I$d -I$src -I$src/src -I$src/app {} 2>&1 \
         | grep -A2 'warning:\|error:'" > "$log" 2>/dev/null
    echo "== $app: $(ls "$d"/*.dil.cpp 2>/dev/null | wc -l) files"
    grep -o '\[-W[a-z-]*\]\|error: .\{0,60\}' "$log" | sort | uniq -c | sort -rn | head -12
done
