#!/bin/sh
# s3 fix round: `dilc --check-app` over every app under converted/, apps/ and
# samples/ (a directory with a CMakeLists.txt), with the dilc given (default
# build/fix1019-s3/dilc.exe). Prints each app's summary line and its errors.
#   sh tests/regress/compiler-1019/s3/fix/check_apps.sh [dilc.exe]
DILC=${1:-build/fix1019-s3/dilc.exe}
cd . || exit 1
for d in converted/*/ apps/*/ samples/*/; do
    [ -f "$d/CMakeLists.txt" ] || continue
    out=$("$DILC" --check-app "$d" 2>&1 | grep -v "held by")
    echo "== $d $(echo "$out" | tail -1)"
    echo "$out" | grep -E "error|warning" | grep -v "^dilc: checked" | head -12
done
